// SPDX-License-Identifier: Apache-2.0
#include "app_audio_platform.h"
#include <stdlib.h>
#include <stdatomic.h>
#include "bsp/esp_mosaico.h"
#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "esp_codec_dev_defaults.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

/* A measured 396 ms owner step overflowed the previous 240 ms RX window.
 * Capture keeps 480 ms in DMA; playback depth and its drain contract stay 120 ms. */
#define RECORD_DMA_DESCRIPTORS 48U
#define PLAY_DMA_DESCRIPTORS 16U
#define PLAY_DMA_MAX_MS 120U
#define DMA_FRAME_SAMPLES 160U
#define TRANSFER_TIMEOUT_MS 40U
#define PLAYBACK_PRIME_MS 40U

typedef struct {
    i2s_chan_handle_t tx;
    i2s_chan_handle_t rx;
    const audio_codec_ctrl_if_t *control;
    const audio_codec_if_t *codec;
    i2s_std_config_t format;
    es8311_codec_cfg_t codec_config;
    bool tx_enabled;
    bool rx_enabled;
    bool pa_configured;
    bool playback;
    bool playback_ready;
    uint8_t volume_percent;
    int16_t startup_silence[DMA_FRAME_SAMPLES];
    int64_t transfer_started_us;
    size_t transferred_samples;
    int64_t last_read_finished_us;
    int64_t max_read_gap_us;
    int64_t max_read_us;
    int64_t last_write_finished_us;
    int64_t max_write_gap_us;
    int64_t max_write_us;
    atomic_bool rx_overflow;
} board_audio_t;

static void *music_buffer_alloc(void *context, size_t bytes)
{
    (void)context;
    return heap_caps_malloc(bytes,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
}

static void music_buffer_free(void *context, void *buffer)
{
    (void)context;
    heap_caps_free(buffer);
}

static bool receive_overflow(i2s_chan_handle_t channel, i2s_event_data_t *event, void *context)
{
    (void)channel;
    (void)event;
    board_audio_t *s = context;
    atomic_store_explicit(&s->rx_overflow, true, memory_order_relaxed);
    return false;
}

app_audio_result_t app_audio_platform_set_volume(void *context, uint8_t percent)
{
    board_audio_t *s = context;
    if (!s || percent > 100U) return APP_AUDIO_INVALID_ARGUMENT;
    /* Same default curve as esp_codec_dev: 0..100 -> -50..0 dB; zero mutes PA. */
    if (s->codec && s->playback) {
        const bool audible = s->playback_ready && percent != 0U;
        if (s->codec->set_vol(s->codec, -50.0f + 0.5f * percent) != ESP_CODEC_DEV_OK ||
            s->codec->mute(s->codec, !audible) != ESP_CODEC_DEV_OK ||
            gpio_set_level(BSP_AUDIO_PA_CTRL, audible ? 1 : 0) != ESP_OK) return APP_AUDIO_IO_ERROR;
    }
    s->volume_percent = percent;
    ESP_LOGI("app_audio", "volume=%u%% gain=%.1fdB", (unsigned)percent, (double)(-50.0f + 0.5f * percent));
    return APP_AUDIO_OK;
}

static app_audio_result_t end(void *context)
{
    board_audio_t *s = context;
    bool ok = true;
    const int64_t transfer_elapsed_us = s->transfer_started_us == 0 ? 0 :
        esp_timer_get_time() - s->transfer_started_us;
    /* PA is application owned. Stop sound before touching DMA or shared I2C. */
    s->playback_ready = false;
    if (s->pa_configured && gpio_set_level(BSP_AUDIO_PA_CTRL, 0) != ESP_OK) ok = false;
    if (s->codec != NULL && s->codec->mute(s->codec, true) != ESP_CODEC_DEV_OK) ok = false;
    if (s->rx_enabled) {
        if (i2s_channel_disable(s->rx) == ESP_OK) s->rx_enabled = false;
        else ok = false;
    }
    if (s->tx_enabled) {
        if (i2s_channel_disable(s->tx) == ESP_OK) s->tx_enabled = false;
        else ok = false;
    }
    if (s->transfer_started_us != 0 && !s->rx_enabled && !s->tx_enabled) {
        ESP_LOGI("app_audio", "closed %s: samples=%lu elapsed_ms=%lu overflow=%d read_max_ms=%lu read_gap_max_ms=%lu write_max_ms=%lu write_gap_max_ms=%lu",
                 s->playback ? "playback" : "record", (unsigned long)s->transferred_samples,
                 (unsigned long)(transfer_elapsed_us / 1000LL),
                 (int)atomic_load_explicit(&s->rx_overflow, memory_order_relaxed),
                 (unsigned long)(s->max_read_us / 1000LL),
                 (unsigned long)(s->max_read_gap_us / 1000LL),
                 (unsigned long)(s->max_write_us / 1000LL),
                 (unsigned long)(s->max_write_gap_us / 1000LL));
        s->transfer_started_us = 0;
    }
    if (s->rx != NULL && !s->rx_enabled) {
        if (i2s_del_channel(s->rx) == ESP_OK) s->rx = NULL;
        else ok = false;
    }
    if (s->tx != NULL && !s->tx_enabled) {
        if (i2s_del_channel(s->tx) == ESP_OK) s->tx = NULL;
        else ok = false;
    }
    if (s->codec != NULL) {
        if (s->codec->enable(s->codec, false) != ESP_CODEC_DEV_OK) ok = false;
        if (!ok) return APP_AUDIO_IO_ERROR;
        /* close before delete lets a failed close retain its context for retry. */
        if (s->codec->close(s->codec) != ESP_CODEC_DEV_OK) return APP_AUDIO_IO_ERROR;
        const int result = audio_codec_delete_codec_if(s->codec);
        s->codec = NULL;
        if (result != ESP_CODEC_DEV_OK) return APP_AUDIO_IO_ERROR;
    }
    if (s->control != NULL) {
        /* delete calls close and always frees, including when close reports an
         * error. Never call close twice on the I2C device interface. */
        const int result = audio_codec_delete_ctrl_if(s->control);
        s->control = NULL;
        if (result != ESP_CODEC_DEV_OK) return APP_AUDIO_IO_ERROR;
    }
    /* Shared BSP I2C and VCC/codec rails stay available to display and IMU. */
    return ok ? APP_AUDIO_OK : APP_AUDIO_IO_ERROR;
}

static app_audio_result_t prime_playback(board_audio_t *s, uint32_t rate)
{
    size_t remaining = rate * PLAYBACK_PRIME_MS / 1000U;
    /* Feed clocked zeros while ES8311 and the PA are muted. The first decoded
     * block is ready before begin_rate, so startup never plays stale DMA data. */
    while (remaining) {
        const size_t count = remaining < DMA_FRAME_SAMPLES ? remaining : DMA_FRAME_SAMPLES;
        size_t bytes = 0U;
        const esp_err_t error = i2s_channel_write(s->tx, s->startup_silence,
            count * sizeof(int16_t), &bytes, TRANSFER_TIMEOUT_MS);
        if ((error != ESP_OK && error != ESP_ERR_TIMEOUT) || !bytes ||
            bytes > count * sizeof(int16_t) || bytes % sizeof(int16_t)) return APP_AUDIO_IO_ERROR;
        remaining -= bytes / sizeof(int16_t);
    }
    s->playback_ready = true;
    return app_audio_platform_set_volume(s, s->volume_percent);
}

static app_audio_result_t begin_rate(void *context, bool playback, uint32_t sample_rate)
{
    board_audio_t *s = context;
    if (s->codec != NULL || s->tx != NULL || s->rx != NULL) return APP_AUDIO_INVALID_STATE;
    s->playback = playback;
    s->playback_ready = false;
    s->transferred_samples = 0U;
    s->last_read_finished_us = s->max_read_gap_us = s->max_read_us = 0;
    s->last_write_finished_us = s->max_write_gap_us = s->max_write_us = 0;
    atomic_store_explicit(&s->rx_overflow, false, memory_order_relaxed);
    if (bsp_i2c_init() != ESP_OK || bsp_power_set_vcc_3v3(true) != ESP_OK ||
        bsp_power_set_codec_3v3(true) != ESP_OK) return APP_AUDIO_IO_ERROR;
    if (gpio_set_direction(BSP_AUDIO_PA_CTRL, GPIO_MODE_OUTPUT) != ESP_OK) return APP_AUDIO_IO_ERROR;
    s->pa_configured = true;
    if (gpio_set_level(BSP_AUDIO_PA_CTRL, 0) != ESP_OK) return APP_AUDIO_IO_ERROR;
    vTaskDelay(pdMS_TO_TICKS(10U));
    i2s_chan_config_t channels = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    /* Playback keeps up to 120ms in DMA for local and network audio bursts;
     * capture uses a separate 480 ms scheduling window. */
    uint32_t playback_descriptors = sample_rate * PLAY_DMA_MAX_MS / 1000U / DMA_FRAME_SAMPLES;
    if (playback_descriptors > PLAY_DMA_DESCRIPTORS) playback_descriptors = PLAY_DMA_DESCRIPTORS;
    /* The core's silence tail and settle wait cover this queue at every rate. */
    channels.dma_desc_num = playback ? playback_descriptors : RECORD_DMA_DESCRIPTORS;
    channels.dma_frame_num = DMA_FRAME_SAMPLES;
    channels.auto_clear = true;
    if (i2s_new_channel(&channels, &s->tx, &s->rx) != ESP_OK) return APP_AUDIO_IO_ERROR;
    s->format = (i2s_std_config_t){
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(sample_rate),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = {.mclk=BSP_AUDIO_I2S_MCLK, .bclk=BSP_AUDIO_I2S_SCLK,
                     .ws=BSP_AUDIO_I2S_LRCLK, .dout=BSP_AUDIO_I2S_SDOUT, .din=BSP_AUDIO_I2S_DSIN},
    };
    s->format.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_256;
    /* S31 TX MONO+BOTH duplicates each mono sample onto both wire slots.
     * RX must select LEFT explicitly: the default BOTH also captures the other
     * slot, while the application/DMA sizes count one sample per 16 kHz frame. */
    if (i2s_channel_init_std_mode(s->tx, &s->format) != ESP_OK) return APP_AUDIO_IO_ERROR;
    s->format.slot_cfg.slot_mask = I2S_STD_SLOT_LEFT;
    if (i2s_channel_init_std_mode(s->rx, &s->format) != ESP_OK) return APP_AUDIO_IO_ERROR;
    /* ES8311 needs clocks while programming its sample rate. */
    if (i2s_channel_enable(s->tx) != ESP_OK) return APP_AUDIO_IO_ERROR;
    s->tx_enabled = true;
    audio_codec_i2c_cfg_t control = {.addr=BSP_AUDIO_CODEC_I2C_ADDR, .bus_handle=bsp_i2c_get_handle()};
    s->control = audio_codec_new_i2c_ctrl(&control);
    if (s->control == NULL) return APP_AUDIO_IO_ERROR;
    s->codec_config = (es8311_codec_cfg_t){
        .ctrl_if=s->control, .codec_mode=playback ? ESP_CODEC_DEV_WORK_MODE_DAC : ESP_CODEC_DEV_WORK_MODE_ADC,
        .pa_pin=GPIO_NUM_NC, .use_mclk=true, .no_dac_ref=true,
        .hw_gain={.pa_voltage=5.0f, .codec_dac_voltage=3.3f},
    };
    s->codec = es8311_codec_new(&s->codec_config);
    if (s->codec == NULL) return APP_AUDIO_IO_ERROR;
    esp_codec_dev_sample_info_t sample = {.sample_rate=sample_rate, .bits_per_sample=16, .channel=1};
    if (s->codec->set_fs(s->codec, &sample) != ESP_CODEC_DEV_OK ||
        s->codec->enable(s->codec, true) != ESP_CODEC_DEV_OK ||
        s->codec->mute(s->codec, true) != ESP_CODEC_DEV_OK) return APP_AUDIO_IO_ERROR;
    /* Log before RX starts so console/USB latency cannot fill its DMA queue. */
    ESP_LOGI("app_audio", "open %s: PCM16 %luHz mono; RX=LEFT TX=COPY_BOTH; DMA=%ux%u; PA=%d",
             playback ? "playback" : "record", (unsigned long)sample_rate,
             (unsigned)channels.dma_desc_num, (unsigned)DMA_FRAME_SAMPLES, playback);
    if (playback) {
        if (prime_playback(s, sample_rate) != APP_AUDIO_OK) return APP_AUDIO_IO_ERROR;
    } else {
        const i2s_event_callbacks_t callbacks = {.on_recv_q_ovf=receive_overflow};
        if (i2s_channel_register_event_callback(s->rx, &callbacks, s) != ESP_OK) return APP_AUDIO_IO_ERROR;
        if (s->codec->set_mic_gain(s->codec, 30.0f) != ESP_CODEC_DEV_OK ||
            i2s_channel_enable(s->rx) != ESP_OK) return APP_AUDIO_IO_ERROR;
        s->rx_enabled = true;
    }
    s->transfer_started_us = esp_timer_get_time();
    s->last_read_finished_us = s->transfer_started_us;
    s->last_write_finished_us = s->transfer_started_us;
    return APP_AUDIO_OK;
}

static app_audio_result_t begin(void *context, bool playback)
{
    return begin_rate(context, playback, APP_AUDIO_SAMPLE_RATE);
}

static app_audio_result_t transfer_result(esp_err_t error, size_t bytes, size_t *done)
{
    if ((bytes % sizeof(int16_t)) != 0U) return APP_AUDIO_IO_ERROR;
    *done = bytes / sizeof(int16_t);
    if (error == ESP_OK) return APP_AUDIO_OK;
    return error == ESP_ERR_TIMEOUT ? APP_AUDIO_TIMEOUT : APP_AUDIO_IO_ERROR;
}
static app_audio_result_t read_pcm(void *context, int16_t *pcm, size_t count, size_t *done)
{
    board_audio_t *s = context;
    size_t bytes = 0U;
    const int64_t started = esp_timer_get_time();
    const int64_t gap = started - s->last_read_finished_us;
    if (gap > s->max_read_gap_us) s->max_read_gap_us = gap;
    const esp_err_t error = i2s_channel_read(s->rx, pcm, count * sizeof(*pcm), &bytes, TRANSFER_TIMEOUT_MS);
    s->last_read_finished_us = esp_timer_get_time();
    const int64_t elapsed = s->last_read_finished_us - started;
    if (elapsed > s->max_read_us) s->max_read_us = elapsed;
    if (atomic_load_explicit(&s->rx_overflow, memory_order_relaxed)) {
        ESP_LOGE("app_audio", "RX queue overflow: discard recording and retry after CLEAR");
        return APP_AUDIO_IO_ERROR;
    }
    const app_audio_result_t result = transfer_result(error, bytes, done);
    s->transferred_samples += *done;
    return result;
}
static app_audio_result_t write_pcm(void *context, const int16_t *pcm, size_t count, size_t *done)
{
    board_audio_t *s = context;
    size_t bytes = 0U;
    const int64_t started = esp_timer_get_time();
    const int64_t gap = started - s->last_write_finished_us;
    if (gap > s->max_write_gap_us) s->max_write_gap_us = gap;
    const esp_err_t error = i2s_channel_write(s->tx, pcm, count * sizeof(*pcm), &bytes, TRANSFER_TIMEOUT_MS);
    s->last_write_finished_us = esp_timer_get_time();
    const int64_t elapsed = s->last_write_finished_us - started;
    if (elapsed > s->max_write_us) s->max_write_us = elapsed;
    const app_audio_result_t result = transfer_result(error, bytes, done);
    s->transferred_samples += *done;
    return result;
}
void *app_audio_platform_create(app_audio_io_t *io)
{
    *io = (app_audio_io_t){.begin=begin, .read=read_pcm, .write=write_pcm, .end=end,
                         .simulated=false, .begin_rate=begin_rate,
                         .buffer_alloc=music_buffer_alloc,.buffer_free=music_buffer_free};
    board_audio_t *s = calloc(1U, sizeof(board_audio_t));
    if (s != NULL) { atomic_init(&s->rx_overflow, false); s->volume_percent = 20U; }
    return s;
}
void app_audio_platform_destroy(void *context) { free(context); }
