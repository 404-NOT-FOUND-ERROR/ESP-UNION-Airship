// SPDX-License-Identifier: Apache-2.0
#include "app_audio_platform.h"
#include "app_audio_wake.h"
#include <stdlib.h>
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"

#define APP_AUDIO_TASK_PRIORITY 6U
struct app_audio_os {
    portMUX_TYPE lock;
    SemaphoreHandle_t finished;
    void (*worker)(void *);
    void *context;
    TaskHandle_t task;
    bool joined;
};

app_audio_os_t *app_audio_os_create(void)
{
    app_audio_os_t *os = calloc(1U, sizeof(*os));
    if (os == NULL) return NULL;
    os->lock = (portMUX_TYPE)portMUX_INITIALIZER_UNLOCKED;
    os->finished = xSemaphoreCreateBinary();
    if (os->finished == NULL) { free(os); return NULL; }
    return os;
}

static void run(void *context)
{
    app_audio_os_t *os = context;
    os->worker(os->context);
    xSemaphoreGive(os->finished);
    vTaskSuspend(NULL); /* join reaps the external stack after worker return. */
}

void app_audio_os_lock(app_audio_os_t *os) { portENTER_CRITICAL(&os->lock); }
void app_audio_os_unlock(app_audio_os_t *os) { portEXIT_CRITICAL(&os->lock); }
bool app_audio_os_start(app_audio_os_t *os, void (*worker)(void *), void *context)
{
    os->worker = worker;
    os->context = context;
    /* Opus fixed-point scratch uses alloca. Keep it on this one worker, with
     * 40 KiB budget; record the high-water mark during target acceptance. */
    return xTaskCreateWithCaps(run, "airboat_audio", 40960U, os, APP_AUDIO_TASK_PRIORITY, &os->task,
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS;
}
bool app_audio_os_join(app_audio_os_t *os)
{
    if (!os->joined && xSemaphoreTake(os->finished, pdMS_TO_TICKS(1500U)) == pdTRUE) {
        vTaskDeleteWithCaps(os->task);
        os->task = NULL;
        os->joined = true;
    }
    return os->joined;
}
void app_audio_os_destroy(app_audio_os_t *os) { vSemaphoreDelete(os->finished); free(os); }
void app_audio_os_pause(bool io_paced)
{
    if (io_paced) taskYIELD();
    else vTaskDelay(1U);
}
uint32_t app_audio_os_now(void) { return (uint32_t)(esp_timer_get_time() / 1000LL); }
void app_audio_os_report(const app_audio_snapshot_t *s)
{
    ESP_LOGI("app_audio", "state=%u error=%u generation=%lu samples=%lu ms=%lu rec=%lu play=%lu cancel=%lu internal=%u stack=%u",
             (unsigned)s->state, (unsigned)s->error, (unsigned long)s->generation,
             (unsigned long)s->sample_count, (unsigned long)s->progress_ms,
             (unsigned long)s->completed_recordings, (unsigned long)s->completed_playbacks,
             (unsigned long)s->cancellations, (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)uxTaskGetStackHighWaterMark(NULL));
    if (s->opus_playback)
        ESP_LOGI("app_audio", "opus packets=%lu bytes=%lu decoded=%lu queues=%u/%u delay=%u drained=%u",
                 (unsigned long)s->opus_packets, (unsigned long)s->opus_bytes,
                 (unsigned long)s->opus_decoded_packets, (unsigned)s->opus_tx_high_water,
                 (unsigned)s->opus_rx_high_water, (unsigned)s->opus_delay_samples, (unsigned)s->opus_drained);
    if (s->local_music)
        ESP_LOGI("app_audio", "music id=%u rate=%lu duration_ms=%lu underruns=%lu largest_psram=%u",
            (unsigned)s->music_id,(unsigned long)s->music_sample_rate,
            (unsigned long)s->music_duration_ms,(unsigned long)s->music_underruns,
            (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
}

void app_audio_os_report_voice(const app_audio_voice_snapshot_t *s)
{
    ESP_LOGI("app_voice", "state=%u error=%u turn=%lu captured=%lu played=%lu rate=%lu tx=%lu rx=%lu step_max_ms=%lu internal=%u stack=%u",
        (unsigned)s->state, (unsigned)s->error, (unsigned long)s->generation,
        (unsigned long)s->captured_samples, (unsigned long)s->played_samples,
        (unsigned long)s->playback_rate, (unsigned long)s->encoded_packets,
        (unsigned long)s->decoded_packets, (unsigned long)s->worker_step_max_ms,
        (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)uxTaskGetStackHighWaterMark(NULL));
    if (s->state == APP_AUDIO_VOICE_COMPLETE || s->state == APP_AUDIO_VOICE_ERROR)
        ESP_LOGI("app_voice", "playout turn=%lu prefill_ms=%lu underruns=%lu silence_ms=%lu rx_gap_max_ms=%lu rx_packets=%lu",
            (unsigned long)s->generation, (unsigned long)s->playback_wait_ms, (unsigned long)s->underruns,
            (unsigned long)(s->playback_rate ? (uint64_t)s->silence_samples * 1000U / s->playback_rate : 0U),
            (unsigned long)s->rx_gap_max_ms, (unsigned long)s->received_packets);
}

void app_audio_os_report_wake(const app_audio_wake_snapshot_t *s)
{
    ESP_LOGI("app_wake", "state=%u error=%u window=%lu matches=%lu frames=%lu max_us=%lu short=%lu detected_ms=%lu stack=%u",
        (unsigned)s->state, (unsigned)s->error, (unsigned long)s->generation,
        (unsigned long)s->detections, (unsigned long)s->frames, (unsigned long)s->max_detect_us,
        (unsigned long)s->short_reads, (unsigned long)s->detected_ms,
        (unsigned)uxTaskGetStackHighWaterMark(NULL));
}
