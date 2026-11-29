// SPDX-License-Identifier: Apache-2.0
#include "app_wake_probe.h"
#include "sdkconfig.h"

#if CONFIG_AIRBOAT_WAKE_PROBE
#include <inttypes.h>
#include <stdlib.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_wn_models.h"
#include "model_path.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define PROBE_ROUNDS 2U
#define PROBE_FRAMES 100U
#define PROBE_RATE 16000
#define PROBE_MAX_SAMPLES 2048
#define PROBE_STACK_BYTES 16384U
#define PROBE_WAIT_MS 30000U

static const char *TAG = "app_wake_probe";
extern const uint8_t model_start[] asm("_binary_airboat_wake_model_bin_start");
extern const uint8_t model_end[] asm("_binary_airboat_wake_model_bin_end");

typedef struct {
    SemaphoreHandle_t done;
    TaskHandle_t task;
    esp_err_t result;
} probe_context_t;

static void log_heap(const char *phase, unsigned round)
{
    ESP_LOGI(TAG, "%s round=%u internal=%u largest_internal=%u psram=%u largest_psram=%u stack=%u",
             phase, round,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM),
             (unsigned)uxTaskGetStackHighWaterMark(NULL));
}

static esp_err_t run_round(unsigned round)
{
    log_heap("before", round);
    /* Only the immutable build-generated pack is accepted. The upstream loader
     * is a process-global singleton; this diagnostic is its only caller. */
    const int64_t create_start = esp_timer_get_time();
    srmodel_list_t *models = srmodel_load(model_start);
    if (!models) return ESP_ERR_NO_MEM;
    const esp_wn_iface_t *iface = NULL;
    model_iface_data_t *model = NULL;
    int16_t *samples = NULL;
    esp_err_t result = ESP_ERR_INVALID_RESPONSE;
    if (models->num != 1 || !models->model_name ||
        !models->model_name[0]) goto cleanup;
    iface = esp_wn_handle_from_name(models->model_name[0]);
    if (!iface || !iface->create || !iface->destroy || !iface->detect ||
        !iface->get_samp_rate || !iface->get_samp_chunksize ||
        !iface->get_channel_num) goto cleanup;
    model = iface->create(models->model_name[0], DET_MODE_95);
    if (!model) { result = ESP_ERR_NO_MEM; goto cleanup; }
    const int64_t create_us = esp_timer_get_time() - create_start;
    const int rate = iface->get_samp_rate(model);
    const int channels = iface->get_channel_num(model);
    const int chunk = iface->get_samp_chunksize(model);
    ESP_LOGI(TAG, "loaded round=%u name=%s bytes=%u create_us=%" PRId64 " rate=%d channels=%d chunk=%d",
             round, models->model_name[0], (unsigned)(model_end-model_start),
             create_us, rate, channels, chunk);
    log_heap("loaded", round);
    if (rate != PROBE_RATE || channels != 1 || chunk <= 0 || chunk > PROBE_MAX_SAMPLES) goto cleanup;
    samples = heap_caps_aligned_calloc(16U, (size_t)chunk, sizeof(*samples), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!samples) { result = ESP_ERR_NO_MEM; goto cleanup; }
    uint64_t sum_us = 0U;
    uint64_t max_us = 0U;
    uint64_t first_us = 0U;
    unsigned detections = 0U;
    for (unsigned frame = 0U; frame < PROBE_FRAMES; ++frame) {
        const int64_t start = esp_timer_get_time();
        const int detected = iface->detect(model, samples);
        const uint64_t elapsed = (uint64_t)(esp_timer_get_time() - start);
        if (frame == 0U) first_us = elapsed;
        sum_us += elapsed;
        if (elapsed > max_us) max_us = elapsed;
        if (detected > 0) ++detections;
        vTaskDelay(1U);
    }
    ESP_LOGI(TAG, "summary round=%u frames=%u first_us=%" PRIu64 " mean_us=%" PRIu64
             " max_us=%" PRIu64 " frame_us=%u detections=%u input=silence",
             round, PROBE_FRAMES, first_us, sum_us / PROBE_FRAMES,
             max_us, (unsigned)((uint64_t)chunk * 1000000U / PROBE_RATE), detections);
    result = detections == 0U ? ESP_OK : ESP_ERR_INVALID_RESPONSE;
cleanup:
    heap_caps_free(samples);
    if (model && iface) iface->destroy(model);
    esp_srmodel_deinit(models);
    log_heap("released", round);
    return result;
}

static void worker(void *argument)
{
    probe_context_t *context = argument;
    context->result = ESP_OK;
    for (unsigned round = 1U; round <= PROBE_ROUNDS; ++round) {
        context->result = run_round(round);
        if (context->result != ESP_OK) break;
    }
    ESP_LOGI(TAG, "finished result=%s rounds=%u", esp_err_to_name(context->result), PROBE_ROUNDS);
    xSemaphoreGive(context->done);
    /* The caller reaps a PSRAM-stack task with vTaskDeleteWithCaps after done;
     * freeing the context is safe only after that task has left the CPU. */
    vTaskSuspend(NULL);
}
#endif

esp_err_t app_wake_probe_run(void)
{
#if !CONFIG_AIRBOAT_WAKE_PROBE
    return ESP_ERR_NOT_SUPPORTED;
#else
    probe_context_t *context = calloc(1U, sizeof(*context));
    if (!context) return ESP_ERR_NO_MEM;
    context->done = xSemaphoreCreateBinary();
    if (!context->done) { free(context); return ESP_ERR_NO_MEM; }
    if (xTaskCreateWithCaps(worker, "wake_probe", PROBE_STACK_BYTES, context, 2U,
                           &context->task, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        vSemaphoreDelete(context->done);
        free(context);
        return ESP_ERR_NO_MEM;
    }
    if (xSemaphoreTake(context->done, pdMS_TO_TICKS(PROBE_WAIT_MS)) != pdTRUE) {
        /* No forced deletion in a third-party call. Retain resources, allow
         * product recovery/diagnostics, and report an incomplete audit. */
        ESP_LOGE(TAG, "probe deadline exceeded; retained worker for diagnosis");
        return ESP_ERR_TIMEOUT;
    }
    vTaskDeleteWithCaps(context->task);
    const esp_err_t result = context->result;
    vSemaphoreDelete(context->done);
    free(context);
    return result;
#endif
}
