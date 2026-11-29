// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "app_companion_state.h"

#ifdef __cplusplus
extern "C" {
#endif

#define APP_EXPRESSION_AXIS_COUNT 3
#define APP_EXPRESSION_INTENT_TTL_MS 100U

typedef enum {
    APP_EXPRESSION_CLIP_WAKE = 0,
    APP_EXPRESSION_CLIP_LOOK_AROUND,
    APP_EXPRESSION_CLIP_TAIL_WAG,
    APP_EXPRESSION_CLIP_SPIN_PREVIEW,
    APP_EXPRESSION_CLIP_QUIET,
    APP_EXPRESSION_CLIP_IDLE_LOOK,
    APP_EXPRESSION_CLIP_IDLE_SWAY,
    APP_EXPRESSION_CLIP_SOFT_SETTLE,
} app_expression_clip_t;

typedef enum {
    APP_EXPRESSION_TIMELINE_OK = 0,
    APP_EXPRESSION_TIMELINE_INVALID_ARGUMENT,
    APP_EXPRESSION_TIMELINE_INVALID_CLIP,
} app_expression_timeline_result_t;

typedef struct {
    uint32_t started_at_ms;
    uint32_t owner_epoch;
    uint32_t revision;
    app_expression_clip_t clip;
    bool running;
} app_expression_timeline_t;

typedef struct {
    int16_t gaze_x_permille; /**< -1000..1000, left to right. */
    int16_t gaze_y_permille; /**< -1000..1000, up to down. */
    uint16_t eye_open_permille; /**< 0..1000, shut to open. */
    uint16_t smile_permille; /**< 0..1000, neutral to smiling. */
} app_expression_face_t;

typedef struct {
    bool running;
    bool finished;
    bool cancelled;
    app_expression_clip_t clip;
    uint32_t revision;
    uint32_t elapsed_ms;
    uint32_t sampled_at_ms;
    uint32_t action_epoch;
    uint16_t valid_for_ms; /**< Zero after completion or cancellation; at most 100 ms. */
    uint16_t progress_permille;
    app_companion_expression_t expression;
    app_expression_face_t face;
    int16_t motion_axis[APP_EXPRESSION_AXIS_COUNT]; /**< Lift (+up), yaw (+right), thrust (+forward). */
} app_expression_timeline_snapshot_t;

typedef struct {
    int16_t axis[APP_EXPRESSION_AXIS_COUNT]; /**< Normalized intent, -1000..1000. */
} app_expression_motion_intent_t;

/** Initialize a stopped timeline with revision zero. */
app_expression_timeline_result_t app_expression_timeline_init(
    app_expression_timeline_t *timeline);

/** Start or restart one clip under the caller's current action epoch. */
app_expression_timeline_result_t app_expression_timeline_start(
    app_expression_timeline_t *timeline, app_expression_clip_t clip,
    uint32_t now_ms, uint32_t owner_epoch);

/** Cancel the current clip and increment its revision. */
app_expression_timeline_result_t app_expression_timeline_cancel(
    app_expression_timeline_t *timeline);

/** Read the immutable clip duration in milliseconds; zero denotes an invalid clip. */
uint32_t app_expression_timeline_duration_ms(app_expression_clip_t clip);

/** Sample the clip; an epoch mismatch returns a cancelled zero-motion frame. */
app_expression_timeline_result_t app_expression_timeline_sample(
    const app_expression_timeline_t *timeline, uint32_t now_ms,
    uint32_t owner_epoch, app_expression_timeline_snapshot_t *out_snapshot);

/** Read fresh, permitted motion; otherwise return false with zeroed axes. */
bool app_expression_timeline_read_motion(
    const app_expression_timeline_t *timeline,
    const app_expression_timeline_snapshot_t *snapshot,
    const app_companion_state_snapshot_t *state, uint32_t now_ms,
    app_expression_motion_intent_t *out_intent);

#ifdef __cplusplus
}
#endif
