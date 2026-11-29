// SPDX-License-Identifier: Apache-2.0

#include <assert.h>
#include <stdio.h>

#include "app_companion_state.h"

static app_companion_state_snapshot_t read_state(const app_companion_state_t *state)
{
    app_companion_state_snapshot_t snapshot;
    assert(app_companion_state_read(state, &snapshot) == APP_COMPANION_STATE_OK);
    return snapshot;
}

static void test_wake_and_sleep_cycle(void)
{
    app_companion_state_t state;
    app_companion_transition_t transition;
    assert(app_companion_state_init(&state, 100U) == APP_COMPANION_STATE_OK);
    assert(read_state(&state).expression == APP_COMPANION_EXPRESSION_SLEEPING);
    assert(app_companion_state_dispatch(&state, APP_COMPANION_EVENT_TOUCH, 200U,
                                        &transition) == APP_COMPANION_STATE_OK);
    assert(transition.accepted && !transition.cancel_motion);
    assert(read_state(&state).expression == APP_COMPANION_EXPRESSION_WAKING);
    assert(app_companion_state_dispatch(&state, APP_COMPANION_EVENT_TOUCH, 500U,
                                        &transition) == APP_COMPANION_STATE_OK);
    assert(read_state(&state).expression_started_ms == 200U);
    assert(app_companion_state_tick(&state, 1099U) == APP_COMPANION_STATE_OK);
    assert(read_state(&state).expression == APP_COMPANION_EXPRESSION_WAKING);
    assert(app_companion_state_tick(&state, 1100U) == APP_COMPANION_STATE_OK);
    assert(read_state(&state).expression == APP_COMPANION_EXPRESSION_CURIOUS);
    assert(app_companion_state_tick(&state, 5600U) == APP_COMPANION_STATE_OK);
    assert(read_state(&state).expression == APP_COMPANION_EXPRESSION_SLEEPING);
    puts("companion state: touch wake, curious pause and sleep passed");
}

static void test_mode_gate_and_user_preemption(void)
{
    app_companion_state_t state;
    app_companion_transition_t transition;
    app_companion_state_init(&state, 0U);
    assert(app_companion_state_dispatch(&state, APP_COMPANION_EVENT_ENTER_PREVIEW, 10U,
                                        &transition) == APP_COMPANION_STATE_OK);
    app_companion_state_snapshot_t snapshot = read_state(&state);
    assert(snapshot.mode == APP_COMPANION_MODE_PREVIEW && !snapshot.motion_allowed);
    assert(transition.cancel_motion && transition.mode_changed);
    assert(app_companion_state_dispatch(&state, APP_COMPANION_EVENT_ENTER_TETHERED, 20U,
                                        &transition) == APP_COMPANION_STATE_OK);
    snapshot = read_state(&state);
    assert(snapshot.mode == APP_COMPANION_MODE_TETHERED && snapshot.motion_allowed);
    const uint32_t old_epoch = snapshot.action_epoch;
    app_companion_state_dispatch(&state, APP_COMPANION_EVENT_ENTER_TETHERED, 21U,
                                 &transition);
    assert(!transition.cancel_motion && read_state(&state).action_epoch == old_epoch);
    assert(app_companion_state_dispatch(&state, APP_COMPANION_EVENT_USER_CONTROL, 30U,
                                        &transition) == APP_COMPANION_STATE_OK);
    snapshot = read_state(&state);
    assert(transition.cancel_motion && snapshot.action_epoch != old_epoch);
    assert(snapshot.expression == APP_COMPANION_EXPRESSION_WALKING);
    assert(app_companion_state_dispatch(&state, APP_COMPANION_EVENT_USER_STOP, 40U,
                                        &transition) == APP_COMPANION_STATE_OK);
    snapshot = read_state(&state);
    assert(transition.cancel_motion && snapshot.expression == APP_COMPANION_EXPRESSION_CURIOUS);
    puts("companion state: preview gate, tethered entry and user preemption passed");
}

static void test_safety_events_and_recovery(void)
{
    app_companion_state_t state;
    app_companion_transition_t transition;
    app_companion_state_init(&state, 0U);
    app_companion_state_dispatch(&state, APP_COMPANION_EVENT_ENTER_TETHERED, 1U,
                                 &transition);
    assert(app_companion_state_dispatch(&state, APP_COMPANION_EVENT_ESTOP, 2U,
                                        &transition) == APP_COMPANION_STATE_OK);
    app_companion_state_snapshot_t snapshot = read_state(&state);
    assert(transition.cancel_motion && snapshot.startled && snapshot.estop_latched &&
           snapshot.safety_blocked && !snapshot.motion_allowed);
    assert(app_companion_state_dispatch(&state, APP_COMPANION_EVENT_USER_CONTROL, 3U,
                                        &transition) == APP_COMPANION_STATE_OK);
    snapshot = read_state(&state);
    assert(snapshot.startled && !snapshot.motion_allowed);
    app_companion_state_tick(&state, 1202U);
    assert(!read_state(&state).startled && read_state(&state).estop_latched);
    app_companion_state_dispatch(&state, APP_COMPANION_EVENT_DISARM, 1203U,
                                 &transition);
    app_companion_state_dispatch(&state, APP_COMPANION_EVENT_ENTER_TETHERED, 1204U,
                                 &transition);
    assert(!transition.accepted && read_state(&state).safety_blocked);
    app_companion_state_dispatch(&state, APP_COMPANION_EVENT_CLEAR_ESTOP, 1205U, &transition);
    snapshot = read_state(&state);
    assert(snapshot.mode == APP_COMPANION_MODE_BERTH && !snapshot.motion_allowed &&
           !snapshot.estop_latched && !snapshot.safety_blocked);
    assert(app_companion_state_dispatch(&state, APP_COMPANION_EVENT_ENTER_TETHERED, 1206U,
                                        &transition) == APP_COMPANION_STATE_OK);
    snapshot = read_state(&state);
    assert(snapshot.motion_allowed && !snapshot.startled);
    puts("companion state: E-STOP latch, blocked input, clear and explicit re-entry passed");
}

static void test_independent_sensor_and_estop_latches(void)
{
    app_companion_state_t state;
    app_companion_transition_t transition;
    app_companion_state_init(&state, 0U);
    app_companion_state_dispatch(&state, APP_COMPANION_EVENT_ENTER_TETHERED, 1U,
                                 &transition);
    app_companion_state_dispatch(&state, APP_COMPANION_EVENT_SENSOR_STALE, 2U,
                                 &transition);
    app_companion_state_dispatch(&state, APP_COMPANION_EVENT_CLEAR_ESTOP, 3U,
                                 &transition);
    assert(read_state(&state).sensor_stale && read_state(&state).safety_blocked);
    app_companion_state_dispatch(&state, APP_COMPANION_EVENT_ESTOP, 4U, &transition);
    app_companion_state_dispatch(&state, APP_COMPANION_EVENT_SENSOR_RECOVERED, 5U,
                                 &transition);
    assert(!read_state(&state).sensor_stale && read_state(&state).estop_latched &&
           read_state(&state).safety_blocked);
    app_companion_state_dispatch(&state, APP_COMPANION_EVENT_CLEAR_ESTOP, 6U, &transition);
    app_companion_state_snapshot_t snapshot = read_state(&state);
    assert(!snapshot.safety_blocked && !snapshot.motion_allowed &&
           snapshot.mode == APP_COMPANION_MODE_BERTH);
    puts("companion state: independent sensor and E-STOP recovery, no automatic restart passed");
}

static void test_delayed_ticks_and_mode_exit(void)
{
    app_companion_state_t state;
    app_companion_transition_t transition;
    app_companion_state_init(&state, 0U);
    app_companion_state_dispatch(&state, APP_COMPANION_EVENT_TOUCH, 10U, &transition);
    app_companion_state_tick(&state, 10000U);
    assert(read_state(&state).expression == APP_COMPANION_EXPRESSION_SLEEPING);
    app_companion_state_dispatch(&state, APP_COMPANION_EVENT_ENTER_TETHERED, 10001U,
                                 &transition);
    const uint32_t epoch = read_state(&state).action_epoch;
    app_companion_state_dispatch(&state, APP_COMPANION_EVENT_EXIT_TO_BERTH, 10002U,
                                 &transition);
    app_companion_state_snapshot_t snapshot = read_state(&state);
    assert(transition.cancel_motion && transition.mode_changed &&
           snapshot.action_epoch != epoch && !snapshot.motion_allowed &&
           snapshot.mode == APP_COMPANION_MODE_BERTH);
    app_companion_state_tick(&state, 14502U);
    assert(read_state(&state).expression == APP_COMPANION_EXPRESSION_SLEEPING);
    puts("companion state: delayed tick catches up and mode exit returns to rest passed");
}

static void test_wrap_safe_clock_and_arguments(void)
{
    app_companion_state_t state;
    app_companion_transition_t transition;
    assert(app_companion_state_init(&state, 0xfffffff0U) == APP_COMPANION_STATE_OK);
    assert(app_companion_state_dispatch(&state, APP_COMPANION_EVENT_TOUCH,
                                        0xfffffff5U, &transition) == APP_COMPANION_STATE_OK);
    app_companion_state_tick(&state, 0x00000378U);
    assert(read_state(&state).expression == APP_COMPANION_EXPRESSION_WAKING);
    app_companion_state_tick(&state, 0x00000379U);
    assert(read_state(&state).expression == APP_COMPANION_EXPRESSION_CURIOUS);
    assert(app_companion_state_init(NULL, 0U) == APP_COMPANION_STATE_INVALID_ARGUMENT);
    assert(app_companion_state_read(NULL, NULL) == APP_COMPANION_STATE_INVALID_ARGUMENT);
    assert(app_companion_state_dispatch(&state, (app_companion_event_t)99, 0U,
                                        &transition) == APP_COMPANION_STATE_INVALID_ARGUMENT);
    puts("companion state: uint32 millisecond wrap and argument checks passed");
}

int main(void)
{
    test_wake_and_sleep_cycle();
    test_mode_gate_and_user_preemption();
    test_safety_events_and_recovery();
    test_independent_sensor_and_estop_latches();
    test_delayed_ticks_and_mode_exit();
    test_wrap_safe_clock_and_arguments();
    puts("app_companion_state: 6 test groups passed");
    return 0;
}
