// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef int esp_err_t;
enum { ESP_OK = 0, ESP_FAIL = -1, ESP_ERR_NO_MEM = 0x101,
    ESP_ERR_INVALID_ARG, ESP_ERR_INVALID_STATE, ESP_ERR_INVALID_SIZE,
    ESP_ERR_NOT_FOUND, ESP_ERR_NOT_SUPPORTED, ESP_ERR_TIMEOUT, ESP_ERR_INVALID_RESPONSE,
    ESP_ERR_NOT_FINISHED = 0x10C };
const char *esp_err_to_name(esp_err_t err);
void fake_log(const char *tag, const char *format, ...);
#define ESP_LOGI(...) fake_log(__VA_ARGS__)
#define ESP_LOGE(...) fake_log(__VA_ARGS__)
#define ESP_LOGW(...) fake_log(__VA_ARGS__)

typedef unsigned TickType_t;
typedef int BaseType_t;
typedef unsigned UBaseType_t;
typedef struct fake_semaphore *SemaphoreHandle_t;
typedef struct fake_task *TaskHandle_t;
typedef void (*TaskFunction_t)(void *);
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(lock) ((void)(lock))
#define portEXIT_CRITICAL(lock) ((void)(lock))
#define portMAX_DELAY UINT32_MAX
#define pdMS_TO_TICKS(ms) (ms)
#define pdPASS 1
#define pdTRUE 1
#define tskIDLE_PRIORITY 0U
SemaphoreHandle_t xSemaphoreCreateMutex(void);
SemaphoreHandle_t xSemaphoreCreateBinary(void);
BaseType_t xSemaphoreTake(SemaphoreHandle_t lock, TickType_t ticks);
BaseType_t xSemaphoreGive(SemaphoreHandle_t lock);
void vSemaphoreDelete(SemaphoreHandle_t lock);
BaseType_t xTaskCreateWithCaps(TaskFunction_t fn, const char *name, unsigned bytes,
    void *context, UBaseType_t priority, TaskHandle_t *task, UBaseType_t caps);
void vTaskDeleteWithCaps(TaskHandle_t task);
void vTaskSuspend(TaskHandle_t task);
void vTaskDelay(TickType_t ticks);
void vTaskPrioritySet(TaskHandle_t task,UBaseType_t priority);
TickType_t xTaskGetTickCount(void);
int64_t esp_timer_get_time(void);

#define MALLOC_CAP_SPIRAM 1U
#define MALLOC_CAP_8BIT 2U
#define MALLOC_CAP_DMA 4U
#define MALLOC_CAP_INTERNAL 8U
void *heap_caps_calloc(size_t n, size_t bytes, unsigned caps);
void *heap_caps_malloc(size_t bytes, unsigned caps);
void *heap_caps_aligned_calloc(size_t alignment, size_t n, size_t bytes, unsigned caps);
void heap_caps_free(void *memory);
size_t heap_caps_get_free_size(unsigned caps);
size_t heap_caps_get_largest_free_block(unsigned caps);
size_t heap_caps_get_minimum_free_size(unsigned caps);
bool esp_ptr_external_ram(const void *address);
#define ESP_CACHE_MSYNC_FLAG_DIR_M2C 1U
#define ESP_CACHE_MSYNC_FLAG_INVALIDATE 2U
#define ESP_CACHE_MSYNC_FLAG_DIR_C2M 4U
esp_err_t esp_cache_msync(void *data, size_t bytes, unsigned flags);

#define V4L2_PIX_FMT_UYVY 1U
typedef void *mosaico_camera_handle_t;
typedef struct { unsigned slot, buffer_count, frame_timeout_ms, width, height; } mosaico_camera_config_t;
#define MOSAICO_CAMERA_DEFAULT_CONFIG() ((mosaico_camera_config_t){0})
#define MOSAICO_MODULE_MGR_SLOT_LEFT 0U
typedef struct { uint32_t width, height, pixel_format, buffer_count; } mosaico_camera_info_t;
typedef struct { const void *data; size_t size; uint32_t width, height, bytes_per_line, pixel_format; } mosaico_camera_frame_t;
esp_err_t mosaico_camera_new(const mosaico_camera_config_t *config, mosaico_camera_handle_t *out);
esp_err_t mosaico_camera_open(mosaico_camera_handle_t camera);
esp_err_t mosaico_camera_get_info(mosaico_camera_handle_t camera, mosaico_camera_info_t *info);
esp_err_t mosaico_camera_start_stream(mosaico_camera_handle_t camera);
esp_err_t mosaico_camera_get_frame(mosaico_camera_handle_t camera, mosaico_camera_frame_t *frame);
esp_err_t mosaico_camera_return_frame(mosaico_camera_handle_t camera, const mosaico_camera_frame_t *frame);
esp_err_t mosaico_camera_stop_stream(mosaico_camera_handle_t camera);
esp_err_t mosaico_camera_close(mosaico_camera_handle_t camera);
esp_err_t mosaico_camera_del(mosaico_camera_handle_t camera);

typedef void *ppa_client_handle_t;
typedef struct { unsigned oper_type, max_pending_trans_num; } ppa_client_config_t;
typedef struct { const void *buffer; unsigned pic_w, pic_h, block_w, block_h, block_offset_x,
    block_offset_y, srm_cm, yuv_range, yuv_std; } fake_ppa_input_t;
typedef struct { void *buffer; size_t buffer_size; unsigned pic_w, pic_h, srm_cm; } fake_ppa_output_t;
typedef struct { fake_ppa_input_t in; fake_ppa_output_t out; unsigned rotation_angle;
    float scale_x, scale_y; unsigned mode; } ppa_srm_oper_config_t;
enum { PPA_OPERATION_SRM = 1, PPA_SRM_COLOR_MODE_YUV422_UYVY,
    PPA_COLOR_RANGE_LIMIT, PPA_COLOR_CONV_STD_RGB_YUV_BT601, PPA_SRM_COLOR_MODE_RGB888,
    PPA_SRM_ROTATION_ANGLE_90, PPA_TRANS_MODE_BLOCKING };
esp_err_t ppa_register_client(const ppa_client_config_t *config, ppa_client_handle_t *out);
esp_err_t ppa_unregister_client(ppa_client_handle_t ppa);
esp_err_t ppa_do_scale_rotate_mirror(ppa_client_handle_t ppa, const ppa_srm_oper_config_t *operation);

typedef int jpeg_error_t;
typedef void *jpeg_enc_handle_t;
enum { JPEG_ERR_OK = 0, JPEG_ERR_NO_MEM = -2, JPEG_PIXEL_FORMAT_RGB888 = 1 };
typedef struct { int width, height, src_type, quality; bool task_enable; } jpeg_enc_config_t;
#define DEFAULT_JPEG_ENC_CONFIG() ((jpeg_enc_config_t){0})
jpeg_error_t jpeg_enc_open(const jpeg_enc_config_t *config, jpeg_enc_handle_t *out);
jpeg_error_t jpeg_enc_process(jpeg_enc_handle_t encoder, uint8_t *input, int input_bytes,
    uint8_t *output, int output_capacity, int *output_bytes);
jpeg_error_t jpeg_enc_close(jpeg_enc_handle_t encoder);
