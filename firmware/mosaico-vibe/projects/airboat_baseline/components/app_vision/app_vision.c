// SPDX-License-Identifier: Apache-2.0
#include "app_vision.h"
#include "vision_geometry.h"

#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

#include "driver/ppa.h"
#include "esp_cache.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_memory_utils.h"
#include "esp_jpeg_enc.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "linux/videodev2.h"
#include "mosaico_module_camera.h"

#define VISION_TASK_STACK_BYTES 16384U
#define VISION_MAX_CAPTURE_ERRORS 3U
#define VISION_FRAME_TIMEOUT_MS 1000U
#define VISION_BACKGROUND_PERIOD_MS 250U
#define VISION_BACKGROUND_LOG_INTERVAL 40U
#define VISION_PHOTO_QUALITY 75U
#define VISION_CLEANUP_ATTEMPTS 3U
#define VISION_CLEANUP_RETRY_MS 100U
#define VISION_CAMERA_CONTROL_PRIORITY 6U

static const char *TAG = "app_vision";
_Static_assert(APP_VISION_PREVIEW_WIDTH == VISION_DETECT_WIDTH &&
               APP_VISION_PREVIEW_HEIGHT == VISION_DETECT_HEIGHT, "Preview geometry must agree");

struct app_vision {
    app_vision_config_t config;
    SemaphoreHandle_t lock;
    SemaphoreHandle_t done;
    TaskHandle_t task;
    bool stop_requested;
    bool finished;
    bool frame_borrowed;
    mosaico_camera_handle_t camera;
    mosaico_camera_info_t info;
    vision_geometry_t geometry;
    mosaico_camera_frame_t frame;
    ppa_client_handle_t ppa;
    ppa_srm_oper_config_t operation;
    app_person_detect_handle_t detector;
    uint8_t *bgr888;
    size_t bgr888_capacity;
    app_vision_photo_t photo;
    int64_t queued_after_us;
    int64_t started_us;
    int64_t infer_total_us;
    int64_t infer_min_us;
    int64_t infer_max_us;
    app_vision_result_t result;
    app_vision_snapshot_t snapshot;
    const char *phase;
    int64_t phase_started_us, next_stall_log_us;
    portMUX_TYPE preview_lock;
    struct {
        uint16_t *pixels;
        app_vision_result_t result;
        enum { SLOT_FREE = 0, SLOT_WRITING, SLOT_READY, SLOT_HELD } state;
    } preview[APP_VISION_PREVIEW_SLOTS];
};

// One process-wide camera owner, retained until successful session destruction.
static portMUX_TYPE owner_lock = portMUX_INITIALIZER_UNLOCKED;
static bool owner_active;

static void log_heap(const char *checkpoint)
{
    ESP_LOGI(TAG, "%s: free_internal=%u largest_internal=%u min_internal=%u "
                  "free_psram=%u largest_psram=%u min_psram=%u",
             checkpoint,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM),
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM));
}

static bool stopping(struct app_vision *state)
{
    xSemaphoreTake(state->lock, portMAX_DELAY);
    const bool stop = state->stop_requested;
    xSemaphoreGive(state->lock);
    return stop;
}

static void set_phase(struct app_vision *state, const char *phase)
{
    xSemaphoreTake(state->lock,portMAX_DELAY);
    state->phase=phase;
    state->phase_started_us=esp_timer_get_time();
    xSemaphoreGive(state->lock);
}

static esp_err_t open_capture(struct app_vision *state)
{
    mosaico_camera_config_t config = MOSAICO_CAMERA_DEFAULT_CONFIG();
    // Return the single raw buffer after conversion; each requeue starts a new age window.
    config.slot = MOSAICO_MODULE_MGR_SLOT_LEFT;
    config.buffer_count = 1U;
    config.frame_timeout_ms = VISION_FRAME_TIMEOUT_MS;
    config.width = VISION_SOURCE_WIDTH;
    config.height = VISION_SOURCE_HEIGHT;
    esp_err_t err = mosaico_camera_new(&config, &state->camera);
    if (err != ESP_OK) return err;
    err = mosaico_camera_open(state->camera);
    if (err != ESP_OK) return err;
    err = mosaico_camera_get_info(state->camera, &state->info);
    if (err != ESP_OK) return err;
    if (state->info.pixel_format != V4L2_PIX_FMT_UYVY ||
        !vision_geometry_init(state->info.width, state->info.height,
                              state->config.capture_photo, &state->geometry)) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    state->result.width = state->geometry.width;
    state->result.height = state->geometry.height;
    state->bgr888_capacity = state->geometry.capacity;
    state->bgr888 = heap_caps_aligned_calloc(
        VISION_BUFFER_ALIGNMENT, 1U, state->bgr888_capacity,
        MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA | MALLOC_CAP_8BIT);
    if (state->bgr888 == NULL) {
        ESP_LOGE(TAG, "upright buffer allocation failed: bytes=%u", (unsigned)state->bgr888_capacity);
        log_heap("upright allocation failure");
        return ESP_ERR_NO_MEM;
    }
    const ppa_client_config_t ppa_config = {
        .oper_type = PPA_OPERATION_SRM,
        .max_pending_trans_num = 1U,
    };
    err = ppa_register_client(&ppa_config, &state->ppa);
    if (err != ESP_OK) return err;
    if (!state->config.capture_photo) {
        err = app_person_detect_create(&state->detector);
        if (err != ESP_OK) return err;
    }
    // The BSP discards startup frames and requeues inside start_stream().
    // Retain the pre-call time as a conservative bound, committing it on success.
    const int64_t stream_after_us = esp_timer_get_time();
    err = mosaico_camera_start_stream(state->camera);
    if (err != ESP_OK) return err;
    state->queued_after_us = stream_after_us;
    ESP_LOGI(TAG, "camera open: source=%" PRIu32 "x%" PRIu32
                  " UYVY buffers=%u upright=%" PRIu32 "x%" PRIu32
                  " BGR888 full_frame=1 rotate_ccw=90 epoch=%" PRIu32,
             state->info.width, state->info.height, state->info.buffer_count,
             state->result.width, state->result.height, state->config.camera_epoch);
    return ESP_OK;
}

static esp_err_t convert_frame(struct app_vision *state)
{
    const mosaico_camera_frame_t *frame = &state->frame;
    const uint32_t stride = frame->bytes_per_line != 0U ? frame->bytes_per_line : frame->width * 2U;
    if (frame->pixel_format != V4L2_PIX_FMT_UYVY || frame->data == NULL ||
        !vision_geometry_frame_valid(frame->width, frame->height, stride, frame->size)) {
        return ESP_ERR_INVALID_SIZE;
    }
    esp_err_t err = esp_cache_msync((void *)frame->data, frame->size,
                                   ESP_CACHE_MSYNC_FLAG_DIR_M2C | ESP_CACHE_MSYNC_FLAG_INVALIDATE);
    if (err != ESP_OK) return err;
    // Match the BSP photo example: flush CPU writes before PPA overwrites this buffer.
    err = esp_cache_msync(state->bgr888, state->bgr888_capacity,
                          ESP_CACHE_MSYNC_FLAG_DIR_C2M);
    if (err != ESP_OK) return err;
    state->operation = (ppa_srm_oper_config_t) {
        .in = {
            .buffer = frame->data,
            .pic_w = stride / 2U,
            .pic_h = frame->height,
            .block_w = frame->width,
            .block_h = frame->height,
            .srm_cm = PPA_SRM_COLOR_MODE_YUV422_UYVY,
            .yuv_range = PPA_COLOR_RANGE_LIMIT,
            .yuv_std = PPA_COLOR_CONV_STD_RGB_YUV_BT601,
        },
        .out = {
            .buffer = state->bgr888,
            .buffer_size = state->bgr888_capacity,
            .pic_w = state->result.width,
            .pic_h = state->result.height,
            .srm_cm = PPA_SRM_COLOR_MODE_RGB888,
        },
        .rotation_angle = PPA_SRM_ROTATION_ANGLE_90,
        .scale_x = state->geometry.scale,
        .scale_y = state->geometry.scale,
        .mode = PPA_TRANS_MODE_BLOCKING,
    };
    // PPA's RGB888 memory order is BGR; the detector API names that order explicitly.
    err = ppa_do_scale_rotate_mirror(state->ppa, &state->operation);
    if (err != ESP_OK) return err;
    return esp_cache_msync(state->bgr888, state->bgr888_capacity,
                           ESP_CACHE_MSYNC_FLAG_DIR_M2C | ESP_CACHE_MSYNC_FLAG_INVALIDATE);
}

static esp_err_t return_frame(struct app_vision *state);

static esp_err_t capture_photo(struct app_vision *state)
{
    esp_err_t err = mosaico_camera_get_frame(state->camera, &state->frame);
    if (err != ESP_OK) return err;
    state->frame_borrowed = true;
    state->photo.acquired_after_us = state->queued_after_us;
    err = convert_frame(state);
    const esp_err_t returned = return_frame(state);
    if (err == ESP_OK) err = returned;
    return err;
}

static esp_err_t return_frame(struct app_vision *state)
{
    if (!state->frame_borrowed) return ESP_OK;
    const int64_t queued_after_us = esp_timer_get_time();
    const esp_err_t err = mosaico_camera_return_frame(state->camera, &state->frame);
    if (err == ESP_OK) {
        state->frame_borrowed = false;
        state->queued_after_us = queued_after_us;
    }
    return err;
}

static void publish_preview(struct app_vision *state)
{
    if (!state->config.enable_preview) return;
    int slot = -1;
    portENTER_CRITICAL(&state->preview_lock);
    for (unsigned i = 0U; i < APP_VISION_PREVIEW_SLOTS; ++i) {
        if (state->preview[i].state == SLOT_FREE || state->preview[i].state == SLOT_READY) {
            slot = (int)i;
            state->preview[i].state = SLOT_WRITING;
            break;
        }
    }
    portEXIT_CRITICAL(&state->preview_lock);
    if (slot < 0) return;
    // Copy the same upright frame as RGB565; no capture/DMA lease crosses to GSP.
    uint16_t *pixels = state->preview[slot].pixels;
    for (size_t i = 0U; i < APP_VISION_PREVIEW_WIDTH * APP_VISION_PREVIEW_HEIGHT; ++i) {
        const uint8_t *bgr = &state->bgr888[i * 3U];
        pixels[i] = (uint16_t)(((bgr[2] & 0xf8U) << 8) | ((bgr[1] & 0xfcU) << 3) | (bgr[0] >> 3));
    }
    state->preview[slot].result = state->result;
    portENTER_CRITICAL(&state->preview_lock);
    for (unsigned i = 0U; i < APP_VISION_PREVIEW_SLOTS; ++i) {
        if (state->preview[i].state == SLOT_READY) state->preview[i].state = SLOT_FREE;
    }
    state->preview[slot].state = SLOT_READY;
    portEXIT_CRITICAL(&state->preview_lock);
}

static esp_err_t close_capture(struct app_vision *state)
{
    // Every conversion is blocking, so no DMA consumer retains the borrowed frame here.
    esp_err_t first_err = return_frame(state);
    if (state->camera != NULL) {
        esp_err_t err = mosaico_camera_stop_stream(state->camera);
        if (first_err == ESP_OK && err != ESP_OK) first_err = err;
        err = mosaico_camera_close(state->camera);
        if (first_err == ESP_OK && err != ESP_OK) first_err = err;
        err = mosaico_camera_del(state->camera);
        if (first_err == ESP_OK && err != ESP_OK) first_err = err;
        if (err == ESP_OK) state->camera = NULL;
    }
    if (state->ppa != NULL) {
        const esp_err_t err = ppa_unregister_client(state->ppa);
        if (first_err == ESP_OK && err != ESP_OK) first_err = err;
        if (err == ESP_OK) state->ppa = NULL;
    }
    if (state->detector != NULL) {
        const esp_err_t err = app_person_detect_destroy(&state->detector);
        if (first_err == ESP_OK && err != ESP_OK) first_err = err;
    }
    heap_caps_free(state->bgr888);
    state->bgr888 = NULL;
    state->bgr888_capacity = 0U;
    return first_err;
}

static esp_err_t close_capture_with_retry(struct app_vision *state)
{
    vTaskPrioritySet(NULL,VISION_CAMERA_CONTROL_PRIORITY);
    esp_err_t error=ESP_OK;
    for(unsigned attempt=0;attempt<VISION_CLEANUP_ATTEMPTS;++attempt) {
        error=close_capture(state);
        if(error==ESP_OK)break;
        ESP_LOGW(TAG,"camera cleanup retained: attempt=%u error=%s",attempt+1,esp_err_to_name(error));
        if(attempt+1<VISION_CLEANUP_ATTEMPTS)vTaskDelay(pdMS_TO_TICKS(VISION_CLEANUP_RETRY_MS));
    }
    vTaskPrioritySet(NULL,tskIDLE_PRIORITY+1U);
    return error;
}

static esp_err_t process_frame(struct app_vision *state)
{
    set_phase(state,"capture");
    const int64_t capture_start_us = esp_timer_get_time();
    esp_err_t err = mosaico_camera_get_frame(state->camera, &state->frame);
    if (err != ESP_OK) return err;
    state->frame_borrowed = true;
    const int64_t acquired_after_us = state->queued_after_us;
    const int64_t convert_start_us = esp_timer_get_time();
    set_phase(state,"convert");
    err = convert_frame(state);
    const int64_t converted_us = esp_timer_get_time();
    // PPA has finished copying into the owner-held BGR image. Requeue the raw
    // camera buffer now so capture can overlap inference without sharing pixels.
    const esp_err_t return_err = return_frame(state);
    if (err != ESP_OK) return err;
    if (return_err != ESP_OK) return return_err;
    const int64_t inference_start_us = esp_timer_get_time();
    set_phase(state,"inference");
    int count = 0;
    err = app_person_detect_run_bgr888(state->detector, state->bgr888,
                                      (int)state->result.width, (int)state->result.height,
                                      state->result.boxes, APP_VISION_BOX_CAPACITY, &count);
    const int64_t completed_us = esp_timer_get_time();
    if (err != ESP_OK) return err;

    state->result.camera_epoch = state->config.camera_epoch;
    if (++state->result.sequence == 0U) ++state->result.sequence;
    state->result.acquired_after_us = acquired_after_us;
    state->result.completed_us = completed_us;
    state->result.rotation_ccw_degrees = 90U;
    state->result.box_count = (uint8_t)count;
    const int64_t infer_us = completed_us - inference_start_us;
    // Exclude first-frame warm-up from the steady-state inference summary.
    if (state->result.sequence > 1U) {
        state->infer_total_us += infer_us;
        if (infer_us < state->infer_min_us) state->infer_min_us = infer_us;
        if (infer_us > state->infer_max_us) state->infer_max_us = infer_us;
    }
    xSemaphoreTake(state->lock, portMAX_DELAY);
    state->snapshot.state = APP_VISION_RUNNING;
    ++state->snapshot.processed_frames;
    if (count > 0) ++state->snapshot.frames_with_people;
    state->snapshot.latest = state->result;
    xSemaphoreGive(state->lock);

    publish_preview(state);
    const int64_t published_us = esp_timer_get_time();

    const bool background = state->config.background;
    const bool log_frame = background ? state->result.sequence % VISION_BACKGROUND_LOG_INTERVAL == 0U :
        state->result.sequence % 5U == 0U || count > 0;
    if (state->result.sequence == 1U || log_frame) {
        ESP_LOGI(TAG, "frame=%" PRIu32 " epoch=%" PRIu32
                      " acquired_after_us=%" PRId64 " completed_us=%" PRId64
                      " capture_wait_us=%" PRId64 " convert_us=%" PRId64 " inference_us=%" PRId64
                      " preview_us=%" PRId64 " pipeline_us=%" PRId64
                      " age_bound_us=%" PRId64 " people=%d",
                 state->result.sequence, state->result.camera_epoch,
                 acquired_after_us, completed_us, convert_start_us - capture_start_us,
                 converted_us - convert_start_us, infer_us, published_us - completed_us,
                 published_us - capture_start_us, completed_us - acquired_after_us, count);
        for (int index = 0; !background && index < count; ++index) {
            const app_person_detect_box_t *box = &state->result.boxes[index];
            ESP_LOGI(TAG, "box frame=%" PRIu32 " index=%d score=%.4f xyxy=%d,%d,%d,%d",
                     state->result.sequence, index, box->score,
                     box->x1, box->y1, box->x2, box->y2);
        }
    }
    return ESP_OK;
}

static esp_err_t encode_photo(struct app_vision *state, uint8_t *rgb)
{
    const size_t bytes = (size_t)state->result.width * state->result.height * 3U;
    // The verified PPA output is BGR; esp_new_jpeg explicitly expects RGB bytes.
    for (size_t i = 0U; i < bytes; i += 3U) {
        const uint8_t red = rgb[i + 2U];
        rgb[i + 2U] = rgb[i];
        rgb[i] = red;
    }
    state->photo.data = heap_caps_malloc(APP_VISION_JPEG_CAPACITY, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!state->photo.data) return ESP_ERR_NO_MEM;
    jpeg_enc_config_t config = DEFAULT_JPEG_ENC_CONFIG();
    config.width = (int)state->result.width;
    config.height = (int)state->result.height;
    config.src_type = JPEG_PIXEL_FORMAT_RGB888;
    config.quality = VISION_PHOTO_QUALITY;
    config.task_enable = false;
    jpeg_enc_handle_t encoder = NULL;
    int size = 0;
    jpeg_error_t error = jpeg_enc_open(&config, &encoder);
    if (error == JPEG_ERR_OK)
        error = jpeg_enc_process(encoder, rgb, (int)bytes, state->photo.data, APP_VISION_JPEG_CAPACITY, &size);
    if (encoder) {
        const jpeg_error_t closed = jpeg_enc_close(encoder);
        if (error == JPEG_ERR_OK) error = closed;
    }
    if (error != JPEG_ERR_OK || size < 4 || (size_t)size > APP_VISION_JPEG_CAPACITY ||
        state->photo.data[0] != 0xffU || state->photo.data[1] != 0xd8U ||
        state->photo.data[size - 2] != 0xffU || state->photo.data[size - 1] != 0xd9U)
        return error == JPEG_ERR_NO_MEM ? ESP_ERR_NO_MEM : ESP_ERR_INVALID_RESPONSE;
    state->photo.size = (size_t)size;
    state->photo.width = state->result.width;
    state->photo.height = state->result.height;
    ESP_LOGI(TAG, "photo JPEG: %lux%lu bytes=%u camera_released=1",
        (unsigned long)state->photo.width, (unsigned long)state->photo.height, (unsigned)state->photo.size);
    return ESP_OK;
}

static void finish_worker(SemaphoreHandle_t done)
{
    // The owner joins/deletes this WithCaps task before releasing the session.
    // Do not touch session storage after publishing completion.
    xSemaphoreGive(done);
    for (;;) vTaskSuspend(NULL);
}

static void vision_task(void *context)
{
    struct app_vision *state = context;
    uint8_t stack_probe = 0U;
    ESP_LOGI(TAG, "worker stack: address=%p external=%u bytes=%u",
             (void *)&stack_probe, (unsigned)esp_ptr_external_ram(&stack_probe),
             VISION_TASK_STACK_BYTES);
    const unsigned period_ms = state->config.background ?
        VISION_BACKGROUND_PERIOD_MS : APP_VISION_FRAME_PERIOD_MS;
    ESP_LOGI(TAG, "camera session: epoch=%" PRIu32 " frames=%" PRIu32
                  " period_ms=%u background=%u", state->config.camera_epoch,
             state->config.frame_limit, period_ms, state->config.background);
    log_heap("before camera");
    set_phase(state,"open");
    /* The shared I2C driver uses a binary bus semaphore, without priority
     * inheritance. Bound control work alongside UI/audio so an I2C completion
     * cannot remain held by the inference worker at idle priority. */
    vTaskPrioritySet(NULL,VISION_CAMERA_CONTROL_PRIORITY);
    esp_err_t err = open_capture(state);
    vTaskPrioritySet(NULL,tskIDLE_PRIORITY+1U);
    if (err != ESP_OK) ESP_LOGE(TAG, "camera open failed: %s", esp_err_to_name(err));
    state->started_us = esp_timer_get_time();
    state->infer_min_us = INT64_MAX;
    uint32_t consecutive_errors = 0U;
    if (state->config.capture_photo) {
        if (err == ESP_OK && !stopping(state)) err = capture_photo(state);
        // Retain only the small upright image while releasing capture buffers/DMA.
        uint8_t *rgb = state->bgr888;
        state->bgr888 = NULL;
        const esp_err_t cleanup = close_capture_with_retry(state);
        if (err == ESP_OK && cleanup == ESP_OK && !stopping(state)) err = encode_photo(state, rgb);
        if (err != ESP_OK || cleanup != ESP_OK)
            ESP_LOGE(TAG, "photo failed: result=%s cleanup=%s", esp_err_to_name(err), esp_err_to_name(cleanup));
        heap_caps_free(rgb);
        xSemaphoreTake(state->lock, portMAX_DELAY);
        state->snapshot.last_error = err;
        state->snapshot.cleanup_error = cleanup;
        state->snapshot.processed_frames = state->photo.size ? 1U : 0U;
        state->snapshot.state = (err != ESP_OK || cleanup != ESP_OK) ? APP_VISION_FAILED :
            state->stop_requested ? APP_VISION_STOPPED : APP_VISION_COMPLETED;
        state->finished = true;
        xSemaphoreGive(state->lock);
        log_heap("after photo");
        finish_worker(state->done);
        return;
    }
    while (err == ESP_OK && (state->config.frame_limit == 0U ||
           state->result.sequence < state->config.frame_limit) && !stopping(state)) {
        const TickType_t tick = xTaskGetTickCount();
        err = process_frame(state);
        if (err != ESP_OK) {
            xSemaphoreTake(state->lock, portMAX_DELAY);
            ++state->snapshot.capture_errors;
            state->snapshot.last_error = err;
            xSemaphoreGive(state->lock);
            ESP_LOGW(TAG, "capture/convert/detect error=%s", esp_err_to_name(err));
            // Only get-frame timeouts are retryable, and never while a frame is borrowed.
            if (err != ESP_ERR_TIMEOUT || state->frame_borrowed ||
                ++consecutive_errors >= VISION_MAX_CAPTURE_ERRORS) break;
            err = ESP_OK;
        } else {
            consecutive_errors = 0U;
        }
        const TickType_t elapsed = xTaskGetTickCount() - tick;
        const TickType_t period = pdMS_TO_TICKS(period_ms);
        if (!state->config.frame_limit || state->result.sequence < state->config.frame_limit)
            vTaskDelay(elapsed < period ? period - elapsed : 1U);
    }
    const int64_t duration_us = esp_timer_get_time() - state->started_us;
    set_phase(state,"close");
    const esp_err_t cleanup = close_capture_with_retry(state);
    xSemaphoreTake(state->lock, portMAX_DELAY);
    state->snapshot.last_error = err;
    state->snapshot.cleanup_error = cleanup;
    state->snapshot.state = (err != ESP_OK || cleanup != ESP_OK) ? APP_VISION_FAILED :
                             state->stop_requested ? APP_VISION_STOPPED : APP_VISION_COMPLETED;
    state->finished = true;
    xSemaphoreGive(state->lock);
    const uint32_t steady_count = state->result.sequence > 0U ? state->result.sequence - 1U : 0U;
    ESP_LOGI(TAG, "P1 camera summary: frames=%" PRIu32 " people_frames=%" PRIu32
                  " errors=%" PRIu32 " duration_us=%" PRId64
                  " steady_samples=%" PRIu32 " average_us=%" PRId64
                  " min_us=%" PRId64 " max_us=%" PRId64 " cleanup=%s result=%s",
             state->result.sequence, state->snapshot.frames_with_people,
             state->snapshot.capture_errors, duration_us, steady_count,
             steady_count > 0U ? state->infer_total_us / steady_count : 0,
             steady_count > 0U ? state->infer_min_us : 0, state->infer_max_us,
             esp_err_to_name(cleanup), esp_err_to_name(err));
    log_heap("after camera");
    finish_worker(state->done);
}

esp_err_t app_vision_start(const app_vision_config_t *config, app_vision_handle_t *out_handle)
{
    if (config == NULL || out_handle == NULL || *out_handle != NULL ||
        config->camera_epoch == 0U ||
        (config->frame_limit == 0U && !config->enable_preview && !config->background) ||
        (config->background && (config->enable_preview || config->capture_photo)) ||
        config->frame_limit > APP_VISION_PROBE_FRAME_COUNT ||
        (config->capture_photo && (config->frame_limit != 1U || config->enable_preview))) return ESP_ERR_INVALID_ARG;
    struct app_vision *state = calloc(1U, sizeof(*state));
    if (state == NULL) return ESP_ERR_NO_MEM;
    portENTER_CRITICAL(&owner_lock);
    const bool busy = owner_active;
    if (!busy) owner_active = true;
    portEXIT_CRITICAL(&owner_lock);
    if (busy) { free(state); return ESP_ERR_NOT_FINISHED; }
    state->config = *config;
    state->preview_lock = (portMUX_TYPE)portMUX_INITIALIZER_UNLOCKED;
    if (config->enable_preview) {
        for (unsigned i = 0U; i < APP_VISION_PREVIEW_SLOTS; ++i) {
            state->preview[i].pixels = heap_caps_calloc(
                APP_VISION_PREVIEW_WIDTH * APP_VISION_PREVIEW_HEIGHT, sizeof(uint16_t),
                MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
            if (state->preview[i].pixels == NULL) {
                for (unsigned j = 0U; j < i; ++j) heap_caps_free(state->preview[j].pixels);
                portENTER_CRITICAL(&owner_lock);
                owner_active = false;
                portEXIT_CRITICAL(&owner_lock);
                free(state);
                return ESP_ERR_NO_MEM;
            }
        }
    }
    state->lock = xSemaphoreCreateMutex();
    state->done = xSemaphoreCreateBinary();
    if (state->lock == NULL || state->done == NULL) {
        if (state->lock != NULL) vSemaphoreDelete(state->lock);
        if (state->done != NULL) vSemaphoreDelete(state->done);
        for (unsigned i = 0U; i < APP_VISION_PREVIEW_SLOTS; ++i) heap_caps_free(state->preview[i].pixels);
        portENTER_CRITICAL(&owner_lock);
        owner_active = false;
        portEXIT_CRITICAL(&owner_lock);
        free(state);
        return ESP_ERR_NO_MEM;
    }
    // S31's ordinary INTERNAL|8BIT heap includes RTC RAM. ESP-DL SIMD cannot
    // read its stack-resident pointer operands there; use explicit PSRAM caps.
    if (xTaskCreateWithCaps(vision_task, "airboat_vision", VISION_TASK_STACK_BYTES, state,
                            tskIDLE_PRIORITY + 1U, &state->task,
                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        vSemaphoreDelete(state->done);
        vSemaphoreDelete(state->lock);
        for (unsigned i = 0U; i < APP_VISION_PREVIEW_SLOTS; ++i) heap_caps_free(state->preview[i].pixels);
        portENTER_CRITICAL(&owner_lock);
        owner_active = false;
        portEXIT_CRITICAL(&owner_lock);
        free(state);
        return ESP_ERR_NO_MEM;
    }
    *out_handle = state;
    return ESP_OK;
}

esp_err_t app_vision_read(app_vision_handle_t handle, uint32_t max_age_ms,
                         app_vision_snapshot_t *out_snapshot, bool *out_fresh)
{
    if (handle == NULL || out_snapshot == NULL || out_fresh == NULL || max_age_ms == 0U) {
        return ESP_ERR_INVALID_ARG;
    }
    xSemaphoreTake(handle->lock, portMAX_DELAY);
    *out_snapshot = handle->snapshot;
    const int64_t now=esp_timer_get_time();
    const int64_t phase_age=now-handle->phase_started_us;
    const char *stalled=handle->phase && !handle->finished && phase_age>5000000LL &&
        now>=handle->next_stall_log_us ? handle->phase : NULL;
    const bool stop=handle->stop_requested;
    (void)stop; /* Host logging fixtures discard formatting arguments. */
    if (stalled) handle->next_stall_log_us=now+15000000LL;
    xSemaphoreGive(handle->lock);
    if (stalled) ESP_LOGW(TAG,"worker stalled: phase=%s age_ms=%lu frame=%lu stop=%u",
        stalled,(unsigned long)(phase_age/1000LL),(unsigned long)out_snapshot->latest.sequence,stop);
    const int64_t age = esp_timer_get_time() - out_snapshot->latest.acquired_after_us;
    *out_fresh = out_snapshot->state == APP_VISION_RUNNING &&
                  out_snapshot->latest.sequence > 0U && age >= 0 &&
                  age <= (int64_t)max_age_ms * 1000;
    return ESP_OK;
}

esp_err_t app_vision_stop(app_vision_handle_t handle, uint32_t timeout_ms)
{
    if (handle == NULL) return ESP_ERR_INVALID_ARG;
    xSemaphoreTake(handle->lock, portMAX_DELAY);
    handle->stop_requested = true;
    xSemaphoreGive(handle->lock);
    if (xSemaphoreTake(handle->done, pdMS_TO_TICKS(timeout_ms)) != pdTRUE) return ESP_ERR_TIMEOUT;
    xSemaphoreGive(handle->done);
    return handle->snapshot.cleanup_error;
}

esp_err_t app_vision_acquire_preview(app_vision_handle_t handle, app_vision_preview_t *out)
{
    if (handle == NULL || out == NULL || !handle->config.enable_preview) return ESP_ERR_INVALID_ARG;
    esp_err_t err = ESP_ERR_NOT_FOUND;
    portENTER_CRITICAL(&handle->preview_lock);
    for (unsigned i = 0U; i < APP_VISION_PREVIEW_SLOTS; ++i) {
        if (handle->preview[i].state != SLOT_READY) continue;
        handle->preview[i].state = SLOT_HELD;
        out->pixels = handle->preview[i].pixels;
        out->result = handle->preview[i].result;
        out->slot = (uint8_t)i;
        err = ESP_OK;
        break;
    }
    portEXIT_CRITICAL(&handle->preview_lock);
    return err;
}

esp_err_t app_vision_release_preview(app_vision_handle_t handle, const app_vision_preview_t *frame)
{
    if (handle == NULL || frame == NULL || frame->slot >= APP_VISION_PREVIEW_SLOTS) return ESP_ERR_INVALID_ARG;
    esp_err_t err = ESP_ERR_INVALID_STATE;
    portENTER_CRITICAL(&handle->preview_lock);
    if (handle->preview[frame->slot].state == SLOT_HELD &&
        handle->preview[frame->slot].pixels == frame->pixels &&
        handle->preview[frame->slot].result.sequence == frame->result.sequence &&
        handle->config.camera_epoch == frame->result.camera_epoch) {
        handle->preview[frame->slot].state = SLOT_FREE;
        err = ESP_OK;
    }
    portEXIT_CRITICAL(&handle->preview_lock);
    return err;
}

esp_err_t app_vision_destroy(app_vision_handle_t *handle)
{
    if (handle == NULL) return ESP_ERR_INVALID_ARG;
    if (*handle == NULL) return ESP_OK;
    struct app_vision *state = *handle;
    if (xSemaphoreTake(state->done, 0U) != pdTRUE) return ESP_ERR_INVALID_STATE;
    if (state->snapshot.cleanup_error != ESP_OK) {
        xSemaphoreGive(state->done);
        return state->snapshot.cleanup_error;
    }
    for (unsigned i = 0U; i < APP_VISION_PREVIEW_SLOTS; ++i) {
        if (state->preview[i].state == SLOT_HELD) {
            xSemaphoreGive(state->done);
            return ESP_ERR_INVALID_STATE;
        }
    }
    // Completion means peripheral cleanup is done. Delete/join the parked worker
    // before freeing its semaphore or context (also safe when it ran on another core).
    vTaskDeleteWithCaps(state->task);
    state->task = NULL;
    vSemaphoreDelete(state->lock);
    vSemaphoreDelete(state->done);
    for (unsigned i = 0U; i < APP_VISION_PREVIEW_SLOTS; ++i) heap_caps_free(state->preview[i].pixels);
    app_vision_photo_release(&state->photo);
    portENTER_CRITICAL(&owner_lock);
    owner_active = false;
    portEXIT_CRITICAL(&owner_lock);
    free(state);
    *handle = NULL;
    return ESP_OK;
}

esp_err_t app_vision_take_photo(app_vision_handle_t handle, app_vision_photo_t *out)
{
    if (!handle || !out || out->data || !handle->config.capture_photo) return ESP_ERR_INVALID_ARG;
    if (xSemaphoreTake(handle->done, 0U) != pdTRUE) return ESP_ERR_NOT_FOUND;
    xSemaphoreTake(handle->lock, portMAX_DELAY);
    const bool ready = handle->snapshot.state == APP_VISION_COMPLETED &&
        handle->snapshot.cleanup_error == ESP_OK && handle->photo.data && handle->photo.size;
    if (ready) { *out = handle->photo; memset(&handle->photo, 0, sizeof(handle->photo)); }
    xSemaphoreGive(handle->lock);
    xSemaphoreGive(handle->done);
    return ready ? ESP_OK : ESP_ERR_INVALID_STATE;
}

void app_vision_photo_release(app_vision_photo_t *photo)
{
    if (!photo) return;
    heap_caps_free(photo->data);
    memset(photo, 0, sizeof(*photo));
}
