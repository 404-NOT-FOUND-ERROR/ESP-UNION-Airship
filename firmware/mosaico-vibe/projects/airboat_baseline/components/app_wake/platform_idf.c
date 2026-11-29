// SPDX-License-Identifier: Apache-2.0
#include "app_wake.h"
#include "sdkconfig.h"
#include <stdatomic.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_wn_models.h"
#include "model_path.h"

#define WAKE_MODEL_NAME "wn9_xiaosurou_tts2"

struct app_wake {
    srmodel_list_t *models;
    const esp_wn_iface_t *iface;
    model_iface_data_t *model;
    _Alignas(16) int16_t silence[APP_WAKE_SAMPLES];
};
/* ESP-SR's embedded model loader is process-global. This is its one lease. */
static atomic_flag model_owner = ATOMIC_FLAG_INIT;
#if !CONFIG_AIRBOAT_WAKE_PROBE
extern const uint8_t model_start[] asm("_binary_airboat_wake_model_bin_start");
#endif

static bool create_detector(struct app_wake *s)
{
    s->model = s->iface->create(s->models->model_name[0], DET_MODE_95);
    if (!s->model) return false;
    if (s->iface->get_samp_rate(s->model) != APP_WAKE_SAMPLE_RATE ||
        s->iface->get_channel_num(s->model) != 1 ||
        s->iface->get_samp_chunksize(s->model) != APP_WAKE_SAMPLES) {
        s->iface->destroy(s->model);
        s->model = NULL;
        return false;
    }
    /* Cold Flash/SIMD work completes before the microphone DMA starts.
     * WN9 clean() faults in the pinned S31 library; a fresh instance owns
     * each window. Silence prewarm also clears the previous PCM scratch. */
    memset(s->silence, 0, sizeof(s->silence));
    for (unsigned i = 0U; i < 8U; ++i) (void)s->iface->detect(s->model, s->silence);
    return true;
}

bool app_wake_create(app_wake_handle_t *out)
{
    if (!out || *out) return false;
#if CONFIG_AIRBOAT_WAKE_PROBE
    return false; /* Finite resource probe and production owner are exclusive. */
#else
    if (atomic_flag_test_and_set(&model_owner)) return false;
    struct app_wake *s = heap_caps_aligned_calloc(16U, 1U, sizeof(*s), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s) { atomic_flag_clear(&model_owner); return false; }
    s->models = srmodel_load((const char *)model_start);
    if (!s->models || s->models->num != 1 ||
        strcmp(s->models->model_name[0], WAKE_MODEL_NAME) != 0) goto fail;
    s->iface = esp_wn_handle_from_name(s->models->model_name[0]);
    if (!s->iface || !create_detector(s)) goto fail;
    ESP_LOGI("app_wake", "model ready: %s PCM16 16000Hz chunk=512 prewarm=8", WAKE_MODEL_NAME);
    *out = s;
    return true;
fail:
    app_wake_destroy(&s);
    return false;
#endif
}

bool app_wake_reset(app_wake_handle_t s)
{
    if (!s || !s->iface || !s->models) return false;
    if (s->model) s->iface->destroy(s->model);
    s->model = NULL;
    return create_detector(s);
}
int app_wake_detect(app_wake_handle_t s, int16_t *pcm, size_t samples, uint32_t *elapsed_us)
{
    if (!s || !s->model || !pcm || samples != APP_WAKE_SAMPLES || !elapsed_us) return -1;
    memcpy(s->silence, pcm, samples * sizeof(*pcm));
    const int64_t started = esp_timer_get_time();
    const int word = s->iface->detect(s->model, s->silence);
    *elapsed_us = (uint32_t)(esp_timer_get_time() - started);
    return word > 0 ? 1 : 0;
}
void app_wake_destroy(app_wake_handle_t *handle)
{
    if (!handle || !*handle) return;
    struct app_wake *s = *handle;
    if (s->model) s->iface->destroy(s->model);
    esp_srmodel_deinit(s->models);
    heap_caps_free(s);
    *handle = NULL;
    atomic_flag_clear(&model_owner);
}
