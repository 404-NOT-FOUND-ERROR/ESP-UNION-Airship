// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "app_person_detect.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define APP_VISION_BOX_CAPACITY 6U
#define APP_VISION_PROBE_FRAME_COUNT 120U
#define APP_VISION_FRAME_PERIOD_MS 100U
#define APP_VISION_PREVIEW_WIDTH 180U
#define APP_VISION_PREVIEW_HEIGHT 320U
#define APP_VISION_PREVIEW_SLOTS 2U
#define APP_VISION_JPEG_CAPACITY (256U * 1024U)

typedef struct app_vision *app_vision_handle_t;

typedef enum {
    APP_VISION_STARTING = 0,
    APP_VISION_RUNNING,
    APP_VISION_COMPLETED,
    APP_VISION_STOPPED,
    APP_VISION_FAILED,
} app_vision_state_t;

typedef struct {
    uint32_t camera_epoch;  // Nonzero generation assigned by the composition root.
    uint32_t frame_limit;   // 1..120 for a bounded session; 0 for continuous.
    bool enable_preview;   // Allocate two RGB565 preview slots; same-frame boxes.
    bool capture_photo;    // Exactly one JPEG, no detector or preview; frame_limit=1.
    bool background;       // Low-rate detection only; no preview or JPEG buffers.
} app_vision_config_t;

typedef struct {
    uint8_t *data;          // Ownership transfers to caller; release with photo_release.
    size_t size;
    uint32_t width;
    uint32_t height;
    int64_t acquired_after_us;
} app_vision_photo_t;

typedef struct {
    uint32_t camera_epoch;
    uint32_t sequence;
    int64_t acquired_after_us;  // Conservative lower bound, immediately before QBUF.
    int64_t completed_us;       // Device monotonic time; never a freshness origin.
    uint32_t width;             // Upright image pixels, before model resize.
    uint32_t height;
    uint16_t rotation_ccw_degrees;
    uint8_t box_count;
    app_person_detect_box_t boxes[APP_VISION_BOX_CAPACITY];
} app_vision_result_t;

typedef struct {
    const uint16_t *pixels; // Immutable until release; native little-endian RGB565.
    app_vision_result_t result;
    uint8_t slot;
} app_vision_preview_t;

typedef struct {
    app_vision_state_t state;
    esp_err_t last_error;
    esp_err_t cleanup_error;
    uint32_t processed_frames;
    uint32_t frames_with_people;
    uint32_t capture_errors;
    app_vision_result_t latest;
} app_vision_snapshot_t;

/** Start one single-owner camera session. The output must be NULL.
 * ESP_ERR_NOT_FINISHED means a previous owner still holds the camera. */
esp_err_t app_vision_start(const app_vision_config_t *config, app_vision_handle_t *out_handle);

/** Copy the synchronized value snapshot; fresh checks the capture lower bound. */
esp_err_t app_vision_read(app_vision_handle_t handle, uint32_t max_age_ms,
                         app_vision_snapshot_t *out_snapshot, bool *out_fresh);

/** Nonblocking latest-frame borrow. NOT_FOUND means no unpublished frame. */
esp_err_t app_vision_acquire_preview(app_vision_handle_t handle, app_vision_preview_t *out);

/** Return exactly the borrowed slot; stop/destroy retain outstanding leases. */
esp_err_t app_vision_release_preview(app_vision_handle_t handle, const app_vision_preview_t *frame);

/** Nonblocking JPEG move; out->data must be NULL. After COMPLETED, NOT_FOUND can
 * mean the worker has not signalled completion yet; retry within a caller deadline. */
esp_err_t app_vision_take_photo(app_vision_handle_t handle, app_vision_photo_t *out);
/** Release a moved JPEG and clear the value. NULL/empty is harmless. */
void app_vision_photo_release(app_vision_photo_t *photo);

/** Request stop and wait up to timeout_ms; retain the handle on timeout. */
esp_err_t app_vision_stop(app_vision_handle_t handle, uint32_t timeout_ms);

/** Free a successfully stopped/finished session; retain it on cleanup failure. */
esp_err_t app_vision_destroy(app_vision_handle_t *handle);

#ifdef __cplusplus
}
#endif
