// SPDX-License-Identifier: Apache-2.0

#include <assert.h>
#include <stdio.h>

#include "app_expression_timeline.h"
#include "app_motor_safety.h"

static app_expression_timeline_snapshot_t sample(
    const app_expression_timeline_t *timeline, uint32_t now_ms, uint32_t epoch)
{
    app_expression_timeline_snapshot_t snapshot;
    assert(app_expression_timeline_sample(timeline, now_ms, epoch, &snapshot) ==
           APP_EXPRESSION_TIMELINE_OK);
    return snapshot;
}

static void test_keyframe_interpolation_and_finish(void)
{
    app_expression_timeline_t timeline;
    assert(app_expression_timeline_init(&timeline) == APP_EXPRESSION_TIMELINE_OK);
    assert(app_expression_timeline_start(&timeline, APP_EXPRESSION_CLIP_LOOK_AROUND,
                                         1000U, 7U) == APP_EXPRESSION_TIMELINE_OK);
    app_expression_timeline_snapshot_t snapshot = sample(&timeline, 1650U, 7U);
    assert(snapshot.running && !snapshot.finished && snapshot.motion_axis[1] > 0);
    snapshot = sample(&timeline, 2100U, 7U);
    assert(snapshot.running && snapshot.motion_axis[1] < 0);
    snapshot = sample(&timeline, 3300U, 7U);
    assert(snapshot.finished && !snapshot.running);
    for (size_t axis = 0U; axis < APP_EXPRESSION_AXIS_COUNT; ++axis) {
        assert(snapshot.motion_axis[axis] == 0);
    }
    puts("expression timeline: keyframe interpolation, direction changes and finish passed");
}

static void test_epoch_cancellation_and_restart(void)
{
    app_expression_timeline_t timeline;
    app_expression_timeline_init(&timeline);
    assert(app_expression_timeline_start(&timeline, APP_EXPRESSION_CLIP_TAIL_WAG,
                                         20U, 10U) == APP_EXPRESSION_TIMELINE_OK);
    app_expression_timeline_snapshot_t snapshot = sample(&timeline, 300U, 11U);
    assert(snapshot.cancelled && snapshot.finished && !snapshot.running);
    for (size_t axis = 0U; axis < APP_EXPRESSION_AXIS_COUNT; ++axis) {
        assert(snapshot.motion_axis[axis] == 0);
    }
    assert(app_expression_timeline_start(&timeline, APP_EXPRESSION_CLIP_WAKE,
                                         40U, 11U) == APP_EXPRESSION_TIMELINE_OK);
    snapshot = sample(&timeline, 260U, 11U);
    assert(snapshot.running && snapshot.expression == APP_COMPANION_EXPRESSION_WAKING);
    assert(app_expression_timeline_cancel(&timeline) == APP_EXPRESSION_TIMELINE_OK);
    snapshot = sample(&timeline, 300U, 11U);
    assert(snapshot.finished && !snapshot.running);
    puts("expression timeline: stale epoch cancellation, restart and explicit cancel passed");
}

static void test_wrap_safe_clock_and_arguments(void)
{
    app_expression_timeline_t timeline;
    app_expression_timeline_init(&timeline);
    assert(app_expression_timeline_start(&timeline, APP_EXPRESSION_CLIP_WAKE,
                                         0xfffffff0U, 1U) == APP_EXPRESSION_TIMELINE_OK);
    app_expression_timeline_snapshot_t snapshot = sample(&timeline, 0x000000f0U, 1U);
    assert(snapshot.running && snapshot.elapsed_ms == 256U);
    assert(app_expression_timeline_start(&timeline, (app_expression_clip_t)99,
                                         0U, 0U) == APP_EXPRESSION_TIMELINE_INVALID_CLIP);
    assert(app_expression_timeline_sample(NULL, 0U, 0U, &snapshot) ==
           APP_EXPRESSION_TIMELINE_INVALID_ARGUMENT);
    puts("expression timeline: uint32 millisecond wrap and argument checks passed");
}

static void assert_zero(const app_expression_motion_intent_t *intent)
{
    for (size_t axis = 0U; axis < APP_EXPRESSION_AXIS_COUNT; ++axis) {
        assert(intent->axis[axis] == 0);
    }
}

static void test_mode_expiry_and_epoch_gates(void)
{
    app_companion_state_t state;
    app_companion_state_snapshot_t companion;
    app_companion_transition_t transition;
    app_expression_timeline_t timeline;
    app_expression_motion_intent_t intent;
    app_companion_state_init(&state, 0U);
    app_companion_state_dispatch(&state, APP_COMPANION_EVENT_ENTER_TETHERED, 1U,
                                 &transition);
    app_companion_state_read(&state, &companion);
    app_expression_timeline_init(&timeline);
    app_expression_timeline_start(&timeline, APP_EXPRESSION_CLIP_LOOK_AROUND,
                                  1000U, companion.action_epoch);
    app_expression_timeline_snapshot_t snapshot = sample(
        &timeline, 1650U, companion.action_epoch);
    assert(app_expression_timeline_read_motion(&timeline, &snapshot, &companion,
                                               1749U, &intent));
    assert(intent.axis[1] > 0);
    assert(!app_expression_timeline_read_motion(&timeline, &snapshot, &companion,
                                                1750U, &intent));
    assert_zero(&intent);
    companion.mode = APP_COMPANION_MODE_PREVIEW;
    assert(!app_expression_timeline_read_motion(&timeline, &snapshot, &companion,
                                                1650U, &intent));
    assert_zero(&intent);
    companion.mode = APP_COMPANION_MODE_BERTH;
    assert(!app_expression_timeline_read_motion(&timeline, &snapshot, &companion,
                                                1650U, &intent));
    companion.mode = APP_COMPANION_MODE_TETHERED;
    ++companion.action_epoch;
    assert(!app_expression_timeline_read_motion(&timeline, &snapshot, &companion,
                                                1650U, &intent));
    assert_zero(&intent);
    companion.action_epoch = timeline.owner_epoch;
    assert(app_expression_timeline_start(&timeline, APP_EXPRESSION_CLIP_TAIL_WAG,
                                         1660U, companion.action_epoch) ==
           APP_EXPRESSION_TIMELINE_OK);
    assert(!app_expression_timeline_read_motion(&timeline, &snapshot, &companion,
                                                1660U, &intent));
    assert_zero(&intent);
    puts("expression timeline: berth/preview exclusion, 100ms expiry and current epoch passed");
}

static void test_all_clips_face_bounds_and_final_zero(void)
{
    app_expression_timeline_t timeline;
    app_expression_timeline_init(&timeline);
    for (int clip = APP_EXPRESSION_CLIP_WAKE; clip <= APP_EXPRESSION_CLIP_SOFT_SETTLE; ++clip) {
        app_expression_timeline_start(&timeline, (app_expression_clip_t)clip, 100U, 0U);
        const uint32_t duration = app_expression_timeline_duration_ms((app_expression_clip_t)clip);
        for (uint32_t offset = 0U; offset < duration + 200U; offset += 17U) {
            const app_expression_timeline_snapshot_t snapshot = sample(
                &timeline, 100U + offset, 0U);
            assert(snapshot.face.gaze_x_permille >= -1000 &&
                   snapshot.face.gaze_x_permille <= 1000);
            assert(snapshot.face.gaze_y_permille >= -1000 &&
                   snapshot.face.gaze_y_permille <= 1000);
            assert(snapshot.face.eye_open_permille <= 1000 &&
                   snapshot.face.smile_permille <= 1000);
            assert(snapshot.progress_permille <= 1000 &&
                   snapshot.valid_for_ms <= APP_EXPRESSION_INTENT_TTL_MS);
            if (snapshot.finished) {
                assert(!snapshot.running && snapshot.valid_for_ms == 0U);
                for (size_t axis = 0U; axis < APP_EXPRESSION_AXIS_COUNT; ++axis) {
                    assert(snapshot.motion_axis[axis] == 0);
                }
            }
        }
    }
    puts("expression timeline: eight face/motion clips stay bounded and finish at zero passed");
}

static void test_large_balloon_lobes(void)
{
    app_expression_timeline_t timeline;
    for (unsigned clip=APP_EXPRESSION_CLIP_IDLE_LOOK; clip<=APP_EXPRESSION_CLIP_IDLE_SWAY; ++clip) {
        app_expression_timeline_init(&timeline);
        app_expression_timeline_start(&timeline,(app_expression_clip_t)clip,0,1);
        const uint32_t duration=app_expression_timeline_duration_ms((app_expression_clip_t)clip);
        unsigned lobes=0, active=0, coast=0;
        int sign=0;
        for (uint32_t ms=0; ms<=duration; ++ms) {
            const app_expression_timeline_snapshot_t s=sample(&timeline,ms,1);
            const int next=s.motion_axis[0]>0 ? 1 : s.motion_axis[0]<0 ? -1 : 0;
            if (next) {
                if (!sign) {
                    if (lobes) assert(coast>=1200);
                    sign=next; active=0; coast=0;
                }
                assert(sign==next); /* No direct reversal, even between interpolation samples. */
                ++active;
            } else if (sign) {
                /* Old LOOK translation lobes were 900/650 ms; old SWAY signed
                 * lobes were all <600 ms. Allow integer interpolation edges. */
                const unsigned minimum=clip==APP_EXPRESSION_CLIP_IDLE_LOOK ?
                    (lobes ? 1290U : 1790U) : 1490U;
                assert(active>=minimum);
                ++lobes; sign=0;
            }
            if (!s.motion_axis[0] && !s.motion_axis[1] && !s.motion_axis[2]) ++coast;
        }
        assert(lobes==(clip==APP_EXPRESSION_CLIP_IDLE_LOOK ? 2U : 4U));
    }
    assert(app_expression_timeline_duration_ms(APP_EXPRESSION_CLIP_LOOK_AROUND)==2300);
    assert(app_expression_timeline_duration_ms(APP_EXPRESSION_CLIP_TAIL_WAG)==1700);
    puts("expression timeline: propulsion lobes >=2x baseline, >=1200ms all-axis rests, legacy clips preserved");
}

static void test_eye_lead_spin_preview_and_replay(void)
{
    app_expression_timeline_t timeline;
    app_expression_timeline_init(&timeline);
    app_expression_timeline_start(&timeline, APP_EXPRESSION_CLIP_LOOK_AROUND, 0U, 9U);
    app_expression_timeline_snapshot_t snapshot = sample(&timeline, 300U, 9U);
    assert(snapshot.face.gaze_x_permille > 0 && snapshot.motion_axis[1] == 0);
    const uint32_t revision = snapshot.revision;
    app_expression_timeline_start(&timeline, APP_EXPRESSION_CLIP_LOOK_AROUND, 350U, 9U);
    snapshot = sample(&timeline, 350U, 9U);
    assert(snapshot.revision != revision && snapshot.elapsed_ms == 0U &&
           snapshot.motion_axis[1] == 0);
    const app_companion_state_snapshot_t companion = {
        .mode = APP_COMPANION_MODE_TETHERED,
        .motion_allowed = true,
        .action_epoch = 9U,
    };
    app_expression_motion_intent_t intent;
    app_expression_timeline_start(&timeline, APP_EXPRESSION_CLIP_SPIN_PREVIEW, 0U, 9U);
    snapshot = sample(&timeline, 600U, 9U);
    assert(snapshot.motion_axis[1] > 0);
    assert(!app_expression_timeline_read_motion(&timeline, &snapshot, &companion,
                                                600U, &intent));
    assert_zero(&intent);
    puts("expression timeline: eyes lead body, deterministic replay and spin stays preview passed");
}

static void test_safe_chain_preemption(void)
{
    app_companion_state_t state;
    app_companion_state_snapshot_t companion;
    app_companion_transition_t transition;
    app_expression_timeline_t timeline;
    app_expression_motion_intent_t intent;
    app_motor_safety_handle_t motor = NULL;
    app_motor_safety_snapshot_t motor_snapshot;
    assert(app_motor_safety_create(&motor) == APP_MOTOR_SAFETY_OK);
    app_companion_state_init(&state, 0U);
    app_companion_state_dispatch(&state, APP_COMPANION_EVENT_ENTER_TETHERED, 1U,
                                 &transition);
    app_companion_state_read(&state, &companion);
    app_expression_timeline_init(&timeline);
    app_expression_timeline_start(&timeline, APP_EXPRESSION_CLIP_LOOK_AROUND, 1000U,
                                  companion.action_epoch);
    app_expression_timeline_snapshot_t snapshot = sample(&timeline, 1650U,
                                                          companion.action_epoch);
    assert(app_expression_timeline_read_motion(&timeline, &snapshot, &companion,
                                               1650U, &intent));
    const app_motor_safety_command_t command = {
        .axis = {intent.axis[0], intent.axis[1], intent.axis[2]},
    };
    assert(app_motor_safety_submit(motor, &command, 1650U) == APP_MOTOR_SAFETY_INVALID_STATE);
    assert(app_motor_safety_arm(motor) == APP_MOTOR_SAFETY_OK);
    assert(app_motor_safety_submit(motor, &command, 1650U) == APP_MOTOR_SAFETY_OK);
    app_motor_safety_tick(motor, 1650U, &motor_snapshot);
    assert(motor_snapshot.motor[APP_MOTOR_SAFETY_YAW].input_a_permille > 0);
    app_companion_state_dispatch(&state, APP_COMPANION_EVENT_USER_CONTROL, 1651U,
                                 &transition);
    app_companion_state_read(&state, &companion);
    assert(transition.cancel_motion);
    assert(!app_expression_timeline_read_motion(&timeline, &snapshot, &companion,
                                                1651U, &intent));
    assert_zero(&intent);
    app_companion_state_dispatch(&state, APP_COMPANION_EVENT_ESTOP, 1652U, &transition);
    app_motor_safety_latch_emergency_stop(motor);
    app_companion_state_read(&state, &companion);
    assert(!app_expression_timeline_read_motion(&timeline, &snapshot, &companion,
                                                1652U, &intent));
    app_motor_safety_tick(motor, 1652U, &motor_snapshot);
    assert(motor_snapshot.emergency_stop_latched && !motor_snapshot.armed &&
           motor_snapshot.motor[APP_MOTOR_SAFETY_YAW].input_a_permille == 0);
    app_motor_safety_destroy(&motor);
    puts("expression timeline: no auto-arm, user preemption and real safety-model E-STOP passed");
}

int main(void)
{
    test_keyframe_interpolation_and_finish();
    test_epoch_cancellation_and_restart();
    test_wrap_safe_clock_and_arguments();
    test_mode_expiry_and_epoch_gates();
    test_all_clips_face_bounds_and_final_zero();
    test_eye_lead_spin_preview_and_replay();
    test_safe_chain_preemption();
    test_large_balloon_lobes();
    puts("app_expression_timeline: 8 test groups passed");
    return 0;
}
