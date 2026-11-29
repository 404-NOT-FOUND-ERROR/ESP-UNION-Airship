// SPDX-License-Identifier: Apache-2.0

#include "app_companion_state.h"

#define WAKE_DURATION_MS 900U
#define CURIOUS_DURATION_MS 4500U
#define STARTLED_DURATION_MS 1200U

static uint32_t elapsed_ms(uint32_t now_ms, uint32_t since_ms)
{
    return now_ms - since_ms;
}

static void bump_action_epoch(app_companion_state_t *state)
{
    ++state->action_epoch;
}

static bool safety_blocked(const app_companion_state_t *state)
{
    return state->estop_latched || state->sensor_stale;
}

static void set_expression(app_companion_state_t *state,
                           app_companion_expression_t expression,
                           uint32_t now_ms)
{
    state->expression = expression;
    state->expression_started_ms = now_ms;
}

static void set_mode(app_companion_state_t *state, app_companion_mode_t mode,
                     uint32_t now_ms)
{
    state->mode = mode;
    state->motion_allowed = mode == APP_COMPANION_MODE_TETHERED &&
                            !state->safety_blocked;
    state->startled = false;
    set_expression(state,
                   mode == APP_COMPANION_MODE_TETHERED && !state->safety_blocked
                   ? APP_COMPANION_EXPRESSION_WALKING
                   : APP_COMPANION_EXPRESSION_DOCKED,
                   now_ms);
}

app_companion_state_result_t app_companion_state_init(
    app_companion_state_t *state, uint32_t now_ms)
{
    if (!state) {
        return APP_COMPANION_STATE_INVALID_ARGUMENT;
    }
    *state = (app_companion_state_t) {
        .mode = APP_COMPANION_MODE_BERTH,
        .expression = APP_COMPANION_EXPRESSION_SLEEPING,
        .resume_expression = APP_COMPANION_EXPRESSION_SLEEPING,
        .expression_started_ms = now_ms,
        .last_user_input_ms = now_ms,
    };
    return APP_COMPANION_STATE_OK;
}

app_companion_state_result_t app_companion_state_dispatch(
    app_companion_state_t *state, app_companion_event_t event, uint32_t now_ms,
    app_companion_transition_t *out_transition)
{
    if (!state || !out_transition || event < APP_COMPANION_EVENT_TOUCH ||
        event > APP_COMPANION_EVENT_SENSOR_RECOVERED) {
        return APP_COMPANION_STATE_INVALID_ARGUMENT;
    }

    *out_transition = (app_companion_transition_t) {.accepted = true};
    switch (event) {
    case APP_COMPANION_EVENT_TOUCH:
        state->last_user_input_ms = now_ms;
        if (state->startled || state->safety_blocked) {
            out_transition->cancel_motion = true;
            break;
        }
        if (state->mode == APP_COMPANION_MODE_TETHERED) {
            set_expression(state, APP_COMPANION_EXPRESSION_WALKING, now_ms);
            bump_action_epoch(state);
            out_transition->cancel_motion = true;
        } else if (state->expression != APP_COMPANION_EXPRESSION_WAKING) {
            const bool awake = state->expression == APP_COMPANION_EXPRESSION_CURIOUS;
            set_expression(state, awake ? APP_COMPANION_EXPRESSION_CURIOUS
                                        : APP_COMPANION_EXPRESSION_WAKING, now_ms);
        }
        break;

    case APP_COMPANION_EVENT_USER_CONTROL:
        state->last_user_input_ms = now_ms;
        out_transition->cancel_motion = true;
        bump_action_epoch(state);
        if (state->mode == APP_COMPANION_MODE_TETHERED &&
            state->motion_allowed && !state->safety_blocked) {
            set_expression(state, APP_COMPANION_EXPRESSION_WALKING, now_ms);
        } else {
            out_transition->accepted = false;
        }
        break;

    case APP_COMPANION_EVENT_USER_STOP:
        state->last_user_input_ms = now_ms;
        out_transition->cancel_motion = true;
        bump_action_epoch(state);
        set_expression(state,
                       state->mode == APP_COMPANION_MODE_BERTH
                       ? APP_COMPANION_EXPRESSION_DOCKED
                       : APP_COMPANION_EXPRESSION_CURIOUS,
                       now_ms);
        break;

    case APP_COMPANION_EVENT_ENTER_PREVIEW:
        if (state->mode == APP_COMPANION_MODE_PREVIEW) {
            break;
        }
        out_transition->cancel_motion = true;
        out_transition->mode_changed = state->mode != APP_COMPANION_MODE_PREVIEW;
        bump_action_epoch(state);
        set_mode(state, APP_COMPANION_MODE_PREVIEW, now_ms);
        state->motion_allowed = false;
        break;

    case APP_COMPANION_EVENT_ENTER_TETHERED:
        out_transition->cancel_motion = true;
        if (state->safety_blocked) {
            out_transition->accepted = false;
            break;
        }
        if (state->mode == APP_COMPANION_MODE_TETHERED && state->motion_allowed) {
            out_transition->cancel_motion = false;
            break;
        }
        out_transition->mode_changed = state->mode != APP_COMPANION_MODE_TETHERED;
        bump_action_epoch(state);
        set_mode(state, APP_COMPANION_MODE_TETHERED, now_ms);
        break;

    case APP_COMPANION_EVENT_EXIT_TO_BERTH:
        out_transition->cancel_motion = true;
        out_transition->mode_changed = state->mode != APP_COMPANION_MODE_BERTH;
        bump_action_epoch(state);
        state->mode = APP_COMPANION_MODE_BERTH;
        state->motion_allowed = false;
        state->startled = false;
        set_expression(state, APP_COMPANION_EXPRESSION_DOCKED, now_ms);
        break;

    case APP_COMPANION_EVENT_ESTOP:
        out_transition->cancel_motion = true;
        bump_action_epoch(state);
        state->estop_latched = true;
        state->motion_allowed = false;
        state->startled = true;
        state->safety_blocked = true;
        state->resume_expression = APP_COMPANION_EXPRESSION_DOCKED;
        set_expression(state, APP_COMPANION_EXPRESSION_STARTLED, now_ms);
        break;

    case APP_COMPANION_EVENT_DISARM:
        out_transition->cancel_motion = true;
        out_transition->mode_changed = state->mode != APP_COMPANION_MODE_BERTH;
        bump_action_epoch(state);
        state->mode = APP_COMPANION_MODE_BERTH;
        state->motion_allowed = false;
        state->startled = false;
        set_expression(state, APP_COMPANION_EXPRESSION_DOCKED, now_ms);
        break;

    case APP_COMPANION_EVENT_CLEAR_ESTOP:
        out_transition->cancel_motion = true;
        out_transition->mode_changed = state->mode != APP_COMPANION_MODE_BERTH;
        bump_action_epoch(state);
        state->estop_latched = false;
        state->motion_allowed = false;
        state->safety_blocked = safety_blocked(state);
        state->startled = state->safety_blocked;
        state->mode = APP_COMPANION_MODE_BERTH;
        state->resume_expression = APP_COMPANION_EXPRESSION_DOCKED;
        set_expression(state, state->startled ? APP_COMPANION_EXPRESSION_STARTLED
                                              : APP_COMPANION_EXPRESSION_DOCKED,
                       now_ms);
        break;

    case APP_COMPANION_EVENT_SENSOR_STALE:
        out_transition->cancel_motion = true;
        bump_action_epoch(state);
        state->sensor_stale = true;
        state->motion_allowed = false;
        state->startled = true;
        state->safety_blocked = true;
        state->resume_expression = APP_COMPANION_EXPRESSION_DOCKED;
        set_expression(state, APP_COMPANION_EXPRESSION_STARTLED, now_ms);
        break;

    case APP_COMPANION_EVENT_SENSOR_RECOVERED:
        out_transition->cancel_motion = true;
        out_transition->mode_changed = state->mode != APP_COMPANION_MODE_BERTH;
        bump_action_epoch(state);
        state->sensor_stale = false;
        state->safety_blocked = safety_blocked(state);
        state->motion_allowed = false;
        state->startled = state->safety_blocked;
        state->mode = APP_COMPANION_MODE_BERTH;
        state->resume_expression = APP_COMPANION_EXPRESSION_DOCKED;
        set_expression(state, state->startled ? APP_COMPANION_EXPRESSION_STARTLED
                                              : APP_COMPANION_EXPRESSION_DOCKED,
                       now_ms);
        break;
    }
    return APP_COMPANION_STATE_OK;
}

app_companion_state_result_t app_companion_state_tick(
    app_companion_state_t *state, uint32_t now_ms)
{
    if (!state) {
        return APP_COMPANION_STATE_INVALID_ARGUMENT;
    }

    const uint32_t age = elapsed_ms(now_ms, state->expression_started_ms);
    if (state->startled && age >= STARTLED_DURATION_MS) {
        state->startled = false;
        state->motion_allowed = false;
        set_expression(state, state->resume_expression,
                       state->expression_started_ms + STARTLED_DURATION_MS);
    }
    if (state->expression == APP_COMPANION_EXPRESSION_WAKING &&
        now_ms - state->expression_started_ms >= WAKE_DURATION_MS) {
        set_expression(state, APP_COMPANION_EXPRESSION_CURIOUS,
                       state->expression_started_ms + WAKE_DURATION_MS);
    }
    if (state->mode == APP_COMPANION_MODE_BERTH &&
        (state->expression == APP_COMPANION_EXPRESSION_CURIOUS ||
         state->expression == APP_COMPANION_EXPRESSION_DOCKED) &&
        now_ms - state->expression_started_ms >= CURIOUS_DURATION_MS) {
        set_expression(state, APP_COMPANION_EXPRESSION_SLEEPING,
                       state->expression_started_ms + CURIOUS_DURATION_MS);
    }
    return APP_COMPANION_STATE_OK;
}

app_companion_state_result_t app_companion_state_read(
    const app_companion_state_t *state,
    app_companion_state_snapshot_t *out_snapshot)
{
    if (!state || !out_snapshot) {
        return APP_COMPANION_STATE_INVALID_ARGUMENT;
    }
    *out_snapshot = (app_companion_state_snapshot_t) {
        .mode = state->mode,
        .expression = state->expression,
        .motion_allowed = state->motion_allowed,
        .startled = state->startled,
        .estop_latched = state->estop_latched,
        .sensor_stale = state->sensor_stale,
        .safety_blocked = state->safety_blocked,
        .action_epoch = state->action_epoch,
        .expression_started_ms = state->expression_started_ms,
        .last_user_input_ms = state->last_user_input_ms,
    };
    return APP_COMPANION_STATE_OK;
}
