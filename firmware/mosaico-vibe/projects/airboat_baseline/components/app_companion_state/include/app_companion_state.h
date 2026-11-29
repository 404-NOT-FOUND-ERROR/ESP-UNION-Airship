// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* These states describe the experience, not the motor safety state. */
typedef enum {
    APP_COMPANION_MODE_BERTH = 0,
    APP_COMPANION_MODE_PREVIEW,
    APP_COMPANION_MODE_TETHERED,
} app_companion_mode_t;

typedef enum {
    APP_COMPANION_EXPRESSION_SLEEPING = 0,
    APP_COMPANION_EXPRESSION_WAKING,
    APP_COMPANION_EXPRESSION_CURIOUS,
    APP_COMPANION_EXPRESSION_WALKING,
    APP_COMPANION_EXPRESSION_STARTLED,
    APP_COMPANION_EXPRESSION_DOCKED,
} app_companion_expression_t;

typedef enum {
    APP_COMPANION_EVENT_TOUCH = 0,
    APP_COMPANION_EVENT_USER_CONTROL,
    APP_COMPANION_EVENT_USER_STOP,
    APP_COMPANION_EVENT_ENTER_PREVIEW,
    APP_COMPANION_EVENT_ENTER_TETHERED,
    APP_COMPANION_EVENT_EXIT_TO_BERTH,
    APP_COMPANION_EVENT_ESTOP,
    APP_COMPANION_EVENT_DISARM,
    APP_COMPANION_EVENT_CLEAR_ESTOP,
    APP_COMPANION_EVENT_SENSOR_STALE,
    APP_COMPANION_EVENT_SENSOR_RECOVERED,
} app_companion_event_t;

typedef enum {
    APP_COMPANION_STATE_OK = 0,
    APP_COMPANION_STATE_INVALID_ARGUMENT,
} app_companion_state_result_t;

typedef struct {
    app_companion_mode_t mode;
    app_companion_expression_t expression;
    bool motion_allowed;
    bool startled;
    bool estop_latched;
    bool sensor_stale;
    bool safety_blocked;
    uint32_t action_epoch;
    uint32_t expression_started_ms;
    uint32_t last_user_input_ms;
} app_companion_state_snapshot_t;

typedef struct {
    app_companion_mode_t mode;
    app_companion_expression_t expression;
    app_companion_expression_t resume_expression;
    bool motion_allowed;
    bool startled;
    bool estop_latched;
    bool sensor_stale;
    bool safety_blocked;
    uint32_t action_epoch;
    uint32_t expression_started_ms;
    uint32_t last_user_input_ms;
} app_companion_state_t;

typedef struct {
    bool accepted;
    bool cancel_motion;
    bool mode_changed;
} app_companion_transition_t;

/** Initialize the experience state in a quiet, zero-output berth. */
app_companion_state_result_t app_companion_state_init(
    app_companion_state_t *state, uint32_t now_ms);

/** Apply one bounded input event in the GSP owner loop. */
app_companion_state_result_t app_companion_state_dispatch(
    app_companion_state_t *state, app_companion_event_t event, uint32_t now_ms,
    app_companion_transition_t *out_transition);

/** Advance timed expression transitions using the owner-loop clock. */
app_companion_state_result_t app_companion_state_tick(
    app_companion_state_t *state, uint32_t now_ms);

/** Copy a stable value snapshot for screen and action consumers. */
app_companion_state_result_t app_companion_state_read(
    const app_companion_state_t *state,
    app_companion_state_snapshot_t *out_snapshot);

#ifdef __cplusplus
}
#endif
