#include "app_person_probe.h"

#include <inttypes.h>

#include "app_person_detect.h"
#include "dl_image_jpeg.hpp"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "sdkconfig.h"

#if CONFIG_AIRBOAT_PERSON_PROBE
static const char *TAG = "app_person_probe";
static constexpr int kBoxCapacity = 6;
static constexpr int kSteadySampleCount = 3;

static_assert(sizeof(app_person_detect_box_t) * kBoxCapacity <= 128U,
              "probe detection buffer must fit the task stack budget");

extern const uint8_t fixed_pedestrian_jpg_start[] asm("_binary_fixed_pedestrian_jpg_start");
extern const uint8_t fixed_pedestrian_jpg_end[] asm("_binary_fixed_pedestrian_jpg_end");

static void log_heap(const char *label)
{
    ESP_LOGI(TAG,
             "%s: free_internal=%u largest_internal=%u min_internal=%u "
             "free_psram=%u largest_psram=%u min_psram=%u",
             label,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM),
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM));
}
#endif

extern "C" esp_err_t app_person_probe_run(void)
{
#if !CONFIG_AIRBOAT_PERSON_PROBE
    return ESP_ERR_NOT_SUPPORTED;
#else
    const size_t jpeg_size = (size_t)(fixed_pedestrian_jpg_end - fixed_pedestrian_jpg_start);
    if (jpeg_size == 0U) {
        return ESP_ERR_INVALID_SIZE;
    }

    ESP_LOGI(TAG, "P0 fixed-image probe: first=1 steady=%d box_capacity=%d",
             kSteadySampleCount, kBoxCapacity);
    log_heap("before decode");
    const int64_t decode_started_us = esp_timer_get_time();
    const dl::image::jpeg_img_t jpeg = {
        .data = const_cast<uint8_t *>(fixed_pedestrian_jpg_start),
        .data_len = jpeg_size,
    };
    dl::image::img_t image = dl::image::sw_decode_jpeg(
        jpeg, dl::image::DL_IMAGE_PIX_TYPE_RGB888);
    const int64_t decode_elapsed_us = esp_timer_get_time() - decode_started_us;
    if (image.data == nullptr || image.width == 0U || image.height == 0U) {
        ESP_LOGE(TAG, "JPEG decode returned no image (%u bytes)", (unsigned)jpeg_size);
        heap_caps_free(image.data);
        return ESP_ERR_INVALID_RESPONSE;
    }
    ESP_LOGI(TAG, "decoded fixed JPEG: %ux%u, %u bytes, decode=%" PRId64 " us",
             (unsigned)image.width, (unsigned)image.height,
             (unsigned)(image.width * image.height * 3U), decode_elapsed_us);
    log_heap("after decode");

    app_person_detect_handle_t detector = nullptr;
    const int64_t create_started_us = esp_timer_get_time();
    esp_err_t err = app_person_detect_create(&detector);
    const int64_t create_elapsed_us = esp_timer_get_time() - create_started_us;
    if (err != ESP_OK) {
        heap_caps_free(image.data);
        ESP_LOGE(TAG, "detector create failed: %s", esp_err_to_name(err));
        log_heap("after failed detector create");
        return err;
    }
    ESP_LOGI(TAG, "detector create=%" PRId64 " us; model loads on first inference",
             create_elapsed_us);
    log_heap("after detector create");

    app_person_detect_box_t boxes[kBoxCapacity] = {};
    int result_count = 0;
    const int64_t inference_started_us = esp_timer_get_time();
    err = app_person_detect_run_rgb888(
        detector,
        static_cast<const unsigned char *>(image.data),
        image.width,
        image.height,
        boxes,
        kBoxCapacity,
        &result_count);
    const int64_t first_inference_elapsed_us = esp_timer_get_time() - inference_started_us;
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "first inference failed: %s", esp_err_to_name(err));
    } else {
        const int first_result_count = result_count;
        ESP_LOGI(TAG,
                 "first inference (lazy model load included)=%" PRId64 " us, boxes=%d",
                 first_inference_elapsed_us, first_result_count);
        log_heap("after first inference");

        int64_t steady_total_us = 0;
        int64_t steady_min_us = INT64_MAX;
        int64_t steady_max_us = 0;
        int completed_samples = 0;
        for (int sample = 0; sample < kSteadySampleCount; ++sample) {
            const int64_t steady_started_us = esp_timer_get_time();
            err = app_person_detect_run_rgb888(
                detector,
                static_cast<const unsigned char *>(image.data),
                image.width,
                image.height,
                boxes,
                kBoxCapacity,
                &result_count);
            const int64_t elapsed_us = esp_timer_get_time() - steady_started_us;
            if (err != ESP_OK) {
                ESP_LOGE(TAG, "steady inference sample %d failed: %s",
                         sample + 1, esp_err_to_name(err));
                break;
            }

            steady_total_us += elapsed_us;
            if (elapsed_us < steady_min_us) {
                steady_min_us = elapsed_us;
            }
            if (elapsed_us > steady_max_us) {
                steady_max_us = elapsed_us;
            }
            ++completed_samples;
            ESP_LOGI(TAG, "steady inference sample=%d/%d time=%" PRId64 " us boxes=%d",
                     sample + 1, kSteadySampleCount, elapsed_us, result_count);
        }

        if (completed_samples == kSteadySampleCount) {
            ESP_LOGI(TAG,
                     "steady inference summary: samples=%d average=%" PRId64
                     " us min=%" PRId64 " us max=%" PRId64 " us",
                     completed_samples,
                     steady_total_us / completed_samples,
                     steady_min_us,
                     steady_max_us);
        }
        log_heap("after steady inference");

        if (err == ESP_OK) {
            ESP_LOGI(TAG, "final result: %d person box(es)", result_count);
        }
        for (int index = 0; index < result_count; ++index) {
            ESP_LOGI(TAG, "box[%d]: score=%.4f x1=%d y1=%d x2=%d y2=%d",
                     index, boxes[index].score, boxes[index].x1, boxes[index].y1,
                     boxes[index].x2, boxes[index].y2);
        }
    }

    const esp_err_t destroy_err = app_person_detect_destroy(&detector);
    heap_caps_free(image.data);
    log_heap("after probe");
    ESP_LOGI(TAG, "P0 probe finished: inference=%s destroy=%s",
             esp_err_to_name(err), esp_err_to_name(destroy_err));
    if (err != ESP_OK) {
        return err;
    }
    return destroy_err;
#endif
}
