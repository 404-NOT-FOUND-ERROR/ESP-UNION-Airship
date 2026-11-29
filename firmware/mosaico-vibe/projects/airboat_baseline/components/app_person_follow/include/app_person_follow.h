// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define APP_PERSON_FOLLOW_BOX_CAPACITY 6U
#define APP_PERSON_FOLLOW_MAX_AGE_MS 600U
#define APP_PERSON_FOLLOW_REACQUIRE_MS 800U

typedef struct {
    int32_t x1;
    int32_t y1;
    int32_t x2;
    int32_t y2;
} app_person_follow_rect_t;

typedef struct {
    uint32_t width;
    uint32_t height;
} app_person_follow_frame_size_t;

typedef struct {
    app_person_follow_rect_t source;
    app_person_follow_rect_t viewport;
    int32_t offset_x;
    int32_t offset_y;
    int32_t scale_num;
    int32_t scale_den;
} app_person_follow_mapping_t;

typedef enum {
    APP_PERSON_FOLLOW_IDLE = 0,
    APP_PERSON_FOLLOW_READY,
    APP_PERSON_FOLLOW_SELECTED,
    APP_PERSON_FOLLOW_LOST,
    APP_PERSON_FOLLOW_REACQUIRING,
} app_person_follow_state_t;

typedef struct {
    app_person_follow_rect_t box;
    uint32_t sequence;
    uint32_t camera_epoch;
    int64_t acquired_after_ms;
} app_person_follow_candidate_t;

typedef struct {
    app_person_follow_state_t state;
    uint32_t camera_epoch;
    uint32_t sequence;
    int64_t acquired_after_ms;
    uint32_t frame_width;
    uint32_t frame_height;
    uint8_t box_count;
    app_person_follow_candidate_t boxes[APP_PERSON_FOLLOW_BOX_CAPACITY];
    int8_t selected_index;
    /** Last confirmed geometry is only a matching anchor, never a live target. */
    app_person_follow_rect_t last_selected_box;
    int64_t last_selected_ms;
    /** Zero uses the established 800ms preview gap. Bounded callers may choose
     * a longer capture-age budget for full-frame inference (maximum 1500ms). */
    uint32_t reacquire_ms;
} app_person_follow_snapshot_t;

/** Calculate a letterboxed, upright image mapping into a display rectangle. */
bool app_person_follow_mapping_init(app_person_follow_mapping_t *mapping,
                                    uint32_t frame_width, uint32_t frame_height,
                                    app_person_follow_rect_t viewport);

/** Map a source-space box into display coordinates using the shared mapping. */
bool app_person_follow_map_box(const app_person_follow_mapping_t *mapping,
                               app_person_follow_rect_t source,
                               app_person_follow_rect_t *out_display);

/** Return true only when the point is inside the displayed image and box. */
bool app_person_follow_hit_test(const app_person_follow_mapping_t *mapping,
                                app_person_follow_rect_t source,
                                int32_t display_x, int32_t display_y);

void app_person_follow_init(app_person_follow_snapshot_t *snapshot);

/** Publish fresh detections; short gaps retain a bounded geometry-only anchor. */
bool app_person_follow_publish(app_person_follow_snapshot_t *snapshot,
                               uint32_t camera_epoch, uint32_t sequence,
                               int64_t acquired_after_ms,
                               uint32_t frame_width, uint32_t frame_height,
                               const app_person_follow_rect_t *boxes,
                               uint8_t box_count, int64_t now_ms,
                               uint32_t max_age_ms);

/** Select the box under a display point. The point uses the same mapping as draw. */
bool app_person_follow_select(app_person_follow_snapshot_t *snapshot,
                              const app_person_follow_mapping_t *mapping,
                              int32_t display_x, int32_t display_y);

/** Expire frames and the reacquisition deadline, including without new frames. */
bool app_person_follow_tick(app_person_follow_snapshot_t *snapshot,
                            int64_t now_ms, uint32_t max_age_ms);

/** Mark a camera generation as closed and clear all target state. */
void app_person_follow_reset(app_person_follow_snapshot_t *snapshot);

#ifdef __cplusplus
}
#endif
