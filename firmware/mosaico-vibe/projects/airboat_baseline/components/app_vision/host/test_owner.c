// SPDX-License-Identifier: Apache-2.0
#include "app_vision.h"
#include "sdk.h"
#include "vision_geometry.h"

#include <assert.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct fake_semaphore { unsigned count; bool mutex; };
struct fake_task { TaskFunction_t entry; void *context; bool parked; };
struct app_person_detect_context { int unused; };
static struct fake_task task;
static jmp_buf worker_end;
static bool task_alive, fail_task, fail_open, fail_clean, frame_held;
static bool fail_return, fail_detector;
static unsigned close_failures,delete_failures;
static unsigned caps_allocations, semaphores, deleted_tasks, frames_returned;
static unsigned detector_calls, camera_closes, cache_step, conversions;
static TickType_t now;
static uint8_t source[1280U * 720U * 2U];

const char *esp_err_to_name(esp_err_t error) { (void)error; return "fixture"; }
void fake_log(const char *tag, const char *format, ...) { (void)tag; (void)format; }

static SemaphoreHandle_t semaphore(bool mutex)
{
    SemaphoreHandle_t value = calloc(1, sizeof(*value));
    assert(value);
    value->mutex = mutex;
    value->count = mutex ? 1U : 0U;
    ++semaphores;
    return value;
}
SemaphoreHandle_t xSemaphoreCreateMutex(void) { return semaphore(true); }
SemaphoreHandle_t xSemaphoreCreateBinary(void) { return semaphore(false); }
BaseType_t xSemaphoreTake(SemaphoreHandle_t value, TickType_t ticks)
{
    (void)ticks;
    if (!value->count) return 0;
    --value->count;
    return pdTRUE;
}
BaseType_t xSemaphoreGive(SemaphoreHandle_t value)
{
    assert(value->count == 0U);
    ++value->count;
    return pdTRUE;
}
void vSemaphoreDelete(SemaphoreHandle_t value)
{
    // A completion waiter must join the worker before destroying its semaphores.
    assert(!task_alive);
    --semaphores;
    free(value);
}
BaseType_t xTaskCreateWithCaps(TaskFunction_t entry, const char *name, unsigned bytes,
    void *context, UBaseType_t priority, TaskHandle_t *out, UBaseType_t caps)
{
    assert(!task_alive && strcmp(name, "airboat_vision") == 0);
    assert(bytes == 16384U && priority == 1U);
    assert(caps == (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (fail_task) return 0;
    task = (struct fake_task){.entry = entry, .context = context};
    task_alive = true;
    *out = &task;
    return pdPASS;
}
void vTaskSuspend(TaskHandle_t value)
{
    assert(value == NULL && task_alive);
    task.parked = true;
    longjmp(worker_end, 1);
}
void vTaskDeleteWithCaps(TaskHandle_t value)
{
    assert(value == &task && task_alive && task.parked && !frame_held);
    task_alive = false;
    ++deleted_tasks;
}
void vTaskDelay(TickType_t ticks) { now += ticks; }
void vTaskPrioritySet(TaskHandle_t value,UBaseType_t priority)
{assert(value==NULL && (priority==1U || priority==6U));}
TickType_t xTaskGetTickCount(void) { return now; }
int64_t esp_timer_get_time(void) { return (int64_t)now++ * 1000; }
bool esp_ptr_external_ram(const void *value) { return value != NULL; }
void *heap_caps_calloc(size_t n, size_t bytes, unsigned caps)
{
    (void)caps;
    void *value = calloc(n, bytes);
    assert(value);
    ++caps_allocations;
    return value;
}
void *heap_caps_malloc(size_t bytes, unsigned caps) { return heap_caps_calloc(1, bytes, caps); }
void *heap_caps_aligned_calloc(size_t alignment, size_t n, size_t bytes, unsigned caps)
{
    assert(alignment == VISION_BUFFER_ALIGNMENT);
    return heap_caps_calloc(n, bytes, caps);
}
void heap_caps_free(void *value) { if (value) { assert(caps_allocations); --caps_allocations; free(value); } }
size_t heap_caps_get_free_size(unsigned caps) { (void)caps; return 1024U * 1024U; }
size_t heap_caps_get_largest_free_block(unsigned caps) { return heap_caps_get_free_size(caps); }
size_t heap_caps_get_minimum_free_size(unsigned caps) { return heap_caps_get_free_size(caps); }
esp_err_t esp_cache_msync(void *data, size_t bytes, unsigned flags)
{
    assert(data && bytes);
    if (data == source) {
        assert(flags == (ESP_CACHE_MSYNC_FLAG_DIR_M2C | ESP_CACHE_MSYNC_FLAG_INVALIDATE));
        assert(cache_step == 0U || cache_step == 4U);
        cache_step = 1U;
    } else if (flags == ESP_CACHE_MSYNC_FLAG_DIR_C2M) {
        assert(cache_step == 1U);
        if (fail_clean) return ESP_FAIL;
        cache_step = 2U;
    } else {
        assert(flags == (ESP_CACHE_MSYNC_FLAG_DIR_M2C | ESP_CACHE_MSYNC_FLAG_INVALIDATE));
        assert(cache_step == 3U);
        cache_step = 4U;
    }
    return ESP_OK;
}
esp_err_t mosaico_camera_new(const mosaico_camera_config_t *config, mosaico_camera_handle_t *out)
{
    assert(config->width == 1280U && config->height == 720U && config->buffer_count == 1U);
    *out = source;
    return ESP_OK;
}
esp_err_t mosaico_camera_open(mosaico_camera_handle_t camera) { assert(camera); return fail_open ? ESP_FAIL : ESP_OK; }
esp_err_t mosaico_camera_get_info(mosaico_camera_handle_t camera, mosaico_camera_info_t *info)
{
    assert(camera);
    *info = (mosaico_camera_info_t){1280U, 720U, V4L2_PIX_FMT_UYVY, 1U};
    return ESP_OK;
}
esp_err_t mosaico_camera_start_stream(mosaico_camera_handle_t camera) { assert(camera); return ESP_OK; }
esp_err_t mosaico_camera_get_frame(mosaico_camera_handle_t camera, mosaico_camera_frame_t *frame)
{
    assert(camera && !frame_held);
    *frame = (mosaico_camera_frame_t){source, sizeof(source), 1280U, 720U, 2560U, V4L2_PIX_FMT_UYVY};
    frame_held = true;
    return ESP_OK;
}
esp_err_t mosaico_camera_return_frame(mosaico_camera_handle_t camera, const mosaico_camera_frame_t *frame)
{
    assert(camera && frame->data == source && frame_held);
    if (fail_return) { fail_return = false; return ESP_FAIL; }
    frame_held = false;
    ++frames_returned;
    // The driver may immediately overwrite the raw DMA buffer after QBUF.
    memset(source, 0xcc, sizeof(source));
    return ESP_OK;
}
esp_err_t mosaico_camera_stop_stream(mosaico_camera_handle_t camera) { assert(camera && !frame_held); return ESP_OK; }
esp_err_t mosaico_camera_close(mosaico_camera_handle_t camera)
{assert(camera && !frame_held);++camera_closes;if(close_failures){--close_failures;return ESP_ERR_TIMEOUT;}return ESP_OK;}
esp_err_t mosaico_camera_del(mosaico_camera_handle_t camera)
{assert(camera);if(delete_failures){--delete_failures;return ESP_ERR_TIMEOUT;}return ESP_OK;}
esp_err_t ppa_register_client(const ppa_client_config_t *config, ppa_client_handle_t *out)
{ assert(config->max_pending_trans_num == 1U); *out = source; return ESP_OK; }
esp_err_t ppa_unregister_client(ppa_client_handle_t ppa) { assert(ppa); return ESP_OK; }
esp_err_t ppa_do_scale_rotate_mirror(ppa_client_handle_t ppa, const ppa_srm_oper_config_t *operation)
{
    assert(ppa && frame_held && cache_step == 2U);
    assert(operation->in.buffer == source && operation->in.block_w == 1280U && operation->in.block_h == 720U);
    assert(operation->in.block_offset_x == 0U && operation->in.block_offset_y == 0U);
    assert(operation->out.pic_w * 16U == operation->out.pic_h * 9U);
    memset(operation->out.buffer, 0x33, operation->out.buffer_size);
    cache_step = 3U;
    ++conversions;
    return ESP_OK;
}
esp_err_t app_person_detect_create(app_person_detect_handle_t *out)
{ *out = calloc(1, sizeof(**out)); assert(*out); return ESP_OK; }
esp_err_t app_person_detect_destroy(app_person_detect_handle_t *handle) { free(*handle); *handle = NULL; return ESP_OK; }
esp_err_t app_person_detect_run_bgr888(app_person_detect_handle_t handle, const unsigned char *pixels,
    int width, int height, app_person_detect_box_t *boxes, int capacity, int *count)
{
    assert(handle && pixels && width == 180 && height == 320 && boxes && capacity == 6);
    assert(cache_step == 4U && !frame_held);
    assert(frames_returned == detector_calls + 1U);
    assert(pixels[0] == 0x33 && pixels[180 * 320 * 3 - 1] == 0x33);
    ++detector_calls;
    if (fail_detector) return ESP_FAIL;
    now += 95U; // Camera DMA can run during this bounded inference interval.
    *count = 0;
    return ESP_OK;
}
jpeg_error_t jpeg_enc_open(const jpeg_enc_config_t *config, jpeg_enc_handle_t *out)
{ assert(!config->task_enable && config->width == 270 && config->height == 480); *out = source; return JPEG_ERR_OK; }
jpeg_error_t jpeg_enc_process(jpeg_enc_handle_t encoder, uint8_t *input, int input_bytes,
    uint8_t *output, int capacity, int *bytes)
{
    assert(encoder && input && input_bytes == 270 * 480 * 3 && capacity >= 4 && !frame_held);
    output[0] = 0xff; output[1] = 0xd8; output[2] = 0xff; output[3] = 0xd9;
    *bytes = 4;
    return JPEG_ERR_OK;
}
jpeg_error_t jpeg_enc_close(jpeg_enc_handle_t encoder) { assert(encoder); return JPEG_ERR_OK; }

static void run_worker(void)
{
    assert(task_alive && !task.parked);
    if (!setjmp(worker_end)) { task.entry(task.context); assert(!"worker returned"); }
    assert(task.parked);
}
static void clean_fixture(void)
{
    assert(!task_alive && !frame_held && semaphores == 0U && caps_allocations == 0U);
    fail_task = fail_open = fail_clean = fail_return = fail_detector = false;
    cache_step = conversions = detector_calls = camera_closes = frames_returned = 0U;
}
static void preview_reopen(void)
{
    const app_vision_config_t config = {.camera_epoch = 1, .frame_limit = 2, .enable_preview = true};
    for (unsigned i = 0; i < 5; ++i) {
        app_vision_handle_t handle = NULL;
        assert(app_vision_start(&config, &handle) == ESP_OK);
        assert(app_vision_stop(handle, 0) == ESP_ERR_TIMEOUT);
        run_worker(); // Stop arrived before first capture; task parks and can be joined.
        assert(app_vision_stop(handle, 0) == ESP_OK);
        assert(app_vision_destroy(&handle) == ESP_OK && !handle);
        clean_fixture();

        assert(app_vision_start(&config, &handle) == ESP_OK);
        assert(app_vision_destroy(&handle) == ESP_ERR_INVALID_STATE && handle);
        run_worker();
        assert(conversions == 2U && detector_calls == 2U && frames_returned == 2U);
        app_vision_preview_t lease = {0};
        assert(app_vision_acquire_preview(handle, &lease) == ESP_OK);
        assert(app_vision_destroy(&handle) == ESP_ERR_INVALID_STATE && task_alive);
        assert(app_vision_release_preview(handle, &lease) == ESP_OK);
        assert(app_vision_stop(handle, 0) == ESP_OK);
        assert(app_vision_destroy(&handle) == ESP_OK && !handle);
        clean_fixture();
    }
}
static void failure_cleanup(void)
{
    const app_vision_config_t config = {.camera_epoch = 2, .frame_limit = 1, .enable_preview = true};
    app_vision_handle_t handle = NULL;
    fail_task = true;
    assert(app_vision_start(&config, &handle) == ESP_ERR_NO_MEM && !handle);
    clean_fixture(); // Start failure released its preview buffers and admission gate.
    fail_open = true;
    assert(app_vision_start(&config, &handle) == ESP_OK);
    run_worker();
    assert(camera_closes == 1U && conversions == 0U);
    assert(app_vision_destroy(&handle) == ESP_OK && !handle);
    clean_fixture();
    fail_clean = true;
    assert(app_vision_start(&config, &handle) == ESP_OK);
    run_worker();
    app_vision_snapshot_t snapshot;
    bool fresh;
    assert(app_vision_read(handle, 1000U, &snapshot, &fresh) == ESP_OK);
    assert(snapshot.state == APP_VISION_FAILED && snapshot.last_error == ESP_FAIL && !fresh);
    assert(frames_returned == 1U && conversions == 0U && detector_calls == 0U);
    assert(app_vision_destroy(&handle) == ESP_OK);
    clean_fixture();
}
static void photo_transfer(void)
{
    const app_vision_config_t config = {.camera_epoch = 3, .frame_limit = 1, .capture_photo = true};
    app_vision_handle_t handle = NULL;
    app_vision_photo_t photo = {0};
    assert(app_vision_start(&config, &handle) == ESP_OK);
    assert(app_vision_take_photo(handle, &photo) == ESP_ERR_NOT_FOUND);
    run_worker();
    assert(conversions == 1U && detector_calls == 0U && frames_returned == 1U);
    assert(app_vision_take_photo(handle, &photo) == ESP_OK && photo.size == 4U);
    assert(app_vision_destroy(&handle) == ESP_OK && !handle);
    assert(photo.data && photo.width == 270U && photo.height == 480U);
    app_vision_photo_release(&photo);
    app_vision_photo_release(&photo);
    clean_fixture();
}

static void detector_failure_releases_camera(void)
{
    const app_vision_config_t config = {.camera_epoch = 4, .frame_limit = 1, .enable_preview = true};
    app_vision_handle_t handle = NULL;
    fail_detector = true;
    assert(app_vision_start(&config, &handle) == ESP_OK);
    run_worker();
    app_vision_snapshot_t snapshot;
    bool fresh;
    assert(app_vision_read(handle, 1000U, &snapshot, &fresh) == ESP_OK);
    assert(snapshot.state == APP_VISION_FAILED && snapshot.last_error == ESP_FAIL && !fresh);
    assert(frames_returned == 1U && !frame_held && camera_closes == 1U);
    assert(app_vision_destroy(&handle) == ESP_OK && !handle);
    clean_fixture();
}

static void failed_requeue_skips_inference(void)
{
    const app_vision_config_t config = {.camera_epoch = 5, .frame_limit = 1, .enable_preview = true};
    app_vision_handle_t handle = NULL;
    fail_return = true;
    assert(app_vision_start(&config, &handle) == ESP_OK);
    run_worker();
    app_vision_snapshot_t snapshot;
    bool fresh;
    assert(app_vision_read(handle, 1000U, &snapshot, &fresh) == ESP_OK);
    assert(snapshot.state == APP_VISION_FAILED && snapshot.last_error == ESP_FAIL && !fresh);
    assert(snapshot.cleanup_error == ESP_OK);
    assert(detector_calls == 0U && frames_returned == 1U && !frame_held);
    assert(app_vision_destroy(&handle) == ESP_OK && !handle);
    clean_fixture();
}
int main(void)
{
    {
        const app_vision_config_t background = {.camera_epoch=9U, .frame_limit=2U, .background=true};
        const app_vision_config_t photo_config = {.camera_epoch=10U, .frame_limit=1U, .capture_photo=true};
        app_vision_handle_t handle=NULL, other=NULL;
        assert(app_vision_start(&background,&handle)==ESP_OK);
        assert(app_vision_start(&photo_config,&other)==ESP_ERR_NOT_FINISHED && !other);
        run_worker();
        app_vision_snapshot_t snapshot;
        bool fresh=false;
        assert(app_vision_read(handle,1000U,&snapshot,&fresh)==ESP_OK);
        assert(snapshot.processed_frames==2U && detector_calls==2U);
        assert(app_vision_stop(handle,0U)==ESP_OK && app_vision_destroy(&handle)==ESP_OK);
        clean_fixture();
    }
    preview_reopen();
    failure_cleanup();
    photo_transfer();
    detector_failure_releases_camera();
    failed_requeue_skips_inference();
    {
        const app_vision_config_t config={.camera_epoch=20,.frame_limit=1,.enable_preview=true};
        app_vision_handle_t handle=NULL;
        assert(app_vision_start(&config,&handle)==ESP_OK);close_failures=delete_failures=1;run_worker();
        assert(app_vision_stop(handle,0)==ESP_OK && app_vision_destroy(&handle)==ESP_OK);
        assert(camera_closes==2U);clean_fixture();
    }
    assert(deleted_tasks == 17U);
    puts("vision owner: early raw-frame return, independent BGR input, failure cleanup, 5 preview/stop reopens, held leases, photo transfer passed");
    return 0;
}
