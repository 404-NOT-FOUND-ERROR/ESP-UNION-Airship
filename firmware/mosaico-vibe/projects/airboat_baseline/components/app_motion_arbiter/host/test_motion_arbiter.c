// SPDX-License-Identifier: Apache-2.0
#include "app_motion_arbiter.h"
#include "fixture.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define START_US 1000000U
#define STEP_US 20000U
#define LEASE_US 100000U
#define CHECK(name) puts(name ": passed")

typedef struct {
    app_motion_arbiter_handle_t owner;
    app_flight_handle_t flight;
    app_motion_guard_t guard;
    app_motion_request_t body, follow;
    app_motion_snapshot_t out;
    app_flight_snapshot_t attitude;
    app_flight_preview_t preview;
    app_imu_snapshot_t sample;
    uint64_t now;
    unsigned submits, cancels;
} fixture_t;

static fixture_t *create(void)
{
    fixture_t *f = calloc(1, sizeof(*f));
    assert(f);
    app_motion_config_t config;
    app_motion_default_config(&config);
    assert(app_motion_arbiter_create(&config, &f->owner));
    app_flight_config_t flight_config;
    app_flight_default_config(&flight_config);
    assert(app_flight_create(&flight_config, &f->flight));
    f->guard.motion_allowed = true;
    f->sample = (app_imu_snapshot_t) {
        .state = APP_IMU_RUNNING, .valid = true, .accel_g = {0, 0, 1},
    };
    f->now = START_US;
    f->sample.timestamp_us = f->now;
    assert(app_flight_update(f->flight, &f->sample, f->now) == APP_FLIGHT_ACCEPTED);
    assert(app_flight_read(f->flight, f->now, &f->attitude));
    assert(app_motion_arbiter_prepare(f->owner, APP_MOTION_BODY_MODE, f->now));
    return f;
}

static void destroy(fixture_t *f)
{
    app_motion_arbiter_destroy(&f->owner);
    app_flight_destroy(&f->flight);
    free(f);
}

static void request(fixture_t *f, app_motion_request_t *r, uint64_t generation,
    uint64_t sequence, float degrees)
{
    *r = (app_motion_request_t) {
        .generation = generation, .active = true,
        .target = {.mode = APP_FLIGHT_HEADING, .epoch = f->attitude.epoch,
            .sequence = sequence, .issued_us = f->now, .expires_us = f->now + LEASE_US,
            .value = degrees, .limit_permille = 150},
    };
}

static void run(fixture_t *f, bool sample)
{
    if (sample) {
        f->sample.timestamp_us = f->now;
        (void)app_flight_update(f->flight, &f->sample, f->now);
    }
    assert(app_flight_read(f->flight, f->now, &f->attitude));
    assert(app_motion_arbiter_update(f->owner, &f->guard, &f->attitude,
        &f->body, &f->follow, f->now, &f->out));
    assert(!(f->out.submit_target && f->out.cancel_target));
    if (f->out.cancel_target) {
        ++f->cancels;
        app_flight_cancel_target(f->flight, f->now);
    }
    if (f->out.submit_target) {
        ++f->submits;
        assert(f->out.target_valid);
        assert(app_flight_set_target(f->flight, &f->out.target, f->now));
    }
    assert(app_flight_preview(f->flight, f->now, &f->preview));
    if (!f->out.target_valid) assert(f->preview.yaw_permille == 0);
}

static void duplicate_and_expiry(void)
{
    fixture_t *f = create();
    request(f, &f->body, 1, 1, 8);
    run(f, true);
    assert(f->out.target_valid && f->submits == 1);
    const uint64_t sequence = f->out.target.sequence, expiry = f->out.target.expires_us;
    f->now += STEP_US;
    run(f, true);
    assert(f->out.target.sequence == sequence && f->out.target.expires_us == expiry && f->submits == 1);
    CHECK("duplicate_read_preserves_original_sequence_and_deadline");
    for (; f->now <= expiry; f->now += STEP_US) run(f, true);
    assert(!f->out.target_valid && f->cancels == 1);
    request(f, &f->body, 1, 2, 8);
    run(f, true);
    assert(!f->out.target_valid);
    request(f, &f->body, 2, 1, -6);
    run(f, true);
    assert(f->out.target_valid && f->out.target.sequence > sequence);
    CHECK("expiry_requires_new_episode_and_global_sequence");
    destroy(f);
}

static void manual_and_pause(void)
{
    for (unsigned kind = 0; kind < 3; ++kind) {
        fixture_t *f = create();
        request(f, &f->body, 1, 1, 6);
        run(f, true);
        f->now += STEP_US;
        if (kind == 2) f->guard.pause_automatic = true;
        else f->guard.manual_source = kind ? APP_MOTION_PHONE : APP_MOTION_TOUCH;
        run(f, true);
        assert(!f->out.target_valid && f->cancels == 1);
        assert(f->out.state == (kind == 2 ? APP_MOTION_PAUSED : APP_MOTION_MANUAL));
        f->now += STEP_US;
        request(f, &f->body, 2, 1, 6); /* Events during takeover are consumed. */
        run(f, true);
        assert(!f->out.target_valid && f->cancels == 1);
        f->guard.manual_source = APP_MOTION_NONE;
        f->guard.pause_automatic = false;
        f->now += STEP_US;
        run(f, true);
        assert(!f->out.target_valid);
        request(f, &f->body, 3, 1, -4);
        run(f, true);
        assert(f->out.target_valid);
        destroy(f);
    }
    CHECK("touch_phone_and_conversation_takeover_no_automatic_resume");
}

static void emergency_stop(void)
{
    fixture_t *f = create();
    request(f, &f->body, 1, 1, 6);
    run(f, true);
    f->now += STEP_US;
    f->guard.emergency_stop = true;
    run(f, true);
    assert(f->out.state == APP_MOTION_ESTOP && !f->out.prepared && f->cancels == 1);
    assert(!app_motion_arbiter_prepare(f->owner, APP_MOTION_FOLLOW_MODE, f->now));
    f->guard.emergency_stop = false;
    run(f, true);
    assert(f->out.emergency_stop);
    assert(app_motion_arbiter_clear(f->owner, f->now));
    request(f, &f->body, 2, 1, -5);
    run(f, true);
    assert(!f->out.target_valid && !f->out.prepared);
    assert(app_motion_arbiter_prepare(f->owner, APP_MOTION_BODY_MODE, f->now));
    run(f, true);
    assert(!f->out.target_valid);
    request(f, &f->body, 3, 1, -5);
    run(f, true);
    assert(f->out.target_valid);
    CHECK("estop_latches_clear_only_disarms_and_prepare_needs_new_episode");
    destroy(f);
}

static void source_switch(void)
{
    fixture_t *f = create();
    request(f, &f->body, 1, 20, 6);
    request(f, &f->follow, 1, 1, -12);
    run(f, true);
    const uint64_t sequence = f->out.target.sequence;
    f->now += STEP_US;
    assert(app_motion_arbiter_prepare(f->owner, APP_MOTION_FOLLOW_MODE, f->now));
    run(f, true);
    assert(f->out.cancel_target && !f->out.target_valid);
    f->now += STEP_US;
    request(f, &f->follow, 2, 1, -12);
    run(f, true);
    assert(f->out.source == APP_MOTION_FOLLOW && f->out.target.sequence > sequence);
    CHECK("mode_switch_stops_old_source_and_remaps_source_local_sequence");
    f->now += STEP_US;
    f->follow.active = false;
    request(f, &f->body, 2, 1, 8);
    run(f, true);
    assert(!f->out.target_valid && f->out.source == APP_MOTION_NONE);
    request(f, &f->follow, 2, 2, -10);
    f->now += STEP_US;
    run(f, true);
    assert(!f->out.target_valid);
    request(f, &f->follow, 3, 1, -10);
    run(f, true);
    assert(f->out.target_valid);
    CHECK("lost_follow_stops_without_falling_back_to_idle_body");
    destroy(f);
}

static void data_and_clock(void)
{
    for (unsigned kind = 0; kind < 6; ++kind) {
        fixture_t *f = create();
        request(f, &f->body, 1, 1, 6);
        run(f, true);
        f->now += STEP_US;
        if (kind == 0) f->attitude.timestamp_us = f->now - 100000;
        if (kind == 1) f->attitude.epoch++;
        if (kind == 2) f->attitude.pitch_deg = 61;
        if (kind == 3) f->attitude.roll_deg = NAN;
        if (kind == 4) f->attitude.timestamp_us = f->now + 1;
        if (kind == 5) f->attitude.heading_valid = false;
        assert(app_motion_arbiter_update(f->owner, &f->guard, &f->attitude,
            &f->body, &f->follow, f->now, &f->out));
        assert(!f->out.target_valid && f->out.cancel_target && f->out.state == APP_MOTION_DATA);
        app_flight_cancel_target(f->flight, f->now);
        f->now += STEP_US;
        run(f, true);
        assert(!f->out.target_valid);
        destroy(f);
    }
    CHECK("stale_reanchor_tilt_nan_future_and_invalid_heading_cancel_episode");
    fixture_t *f = create();
    request(f, &f->body, 1, 1, 6);
    run(f, true);
    f->now--;
    assert(app_motion_arbiter_update(f->owner, &f->guard, &f->attitude,
        &f->body, &f->follow, f->now, &f->out));
    assert(f->out.state == APP_MOTION_CLOCK && !f->out.prepared && f->out.cancel_target);
    assert(!app_motion_arbiter_prepare(f->owner, APP_MOTION_BODY_MODE, f->now));
    f->now += STEP_US + 1;
    app_flight_cancel_target(f->flight, f->now);
    run(f, true);
    assert(!f->out.prepared);
    CHECK("clock_regression_disarms_until_explicit_prepare");
    destroy(f);
}

static void malformed_and_replay(void)
{
    for (unsigned kind = 0; kind < 9; ++kind) {
        fixture_t *f = create();
        request(f, &f->body, 1, 1, 6);
        if (kind == 0) f->body.target.sequence = 0;
        if (kind == 1) f->body.target.value = NAN;
        if (kind == 2) f->body.target.limit_permille = 301;
        if (kind == 3) f->body.target.issued_us++;
        if (kind == 4) f->body.target.expires_us = f->now + 250001;
        if (kind == 5) f->body.target.epoch++;
        if (kind == 6) f->body.target.value = 181;
        if (kind == 7) { f->body.target.mode = APP_FLIGHT_RATE; f->body.target.value = 46; }
        if (kind == 8) f->body.generation = 0;
        run(f, true);
        assert(!f->out.target_valid && !f->out.submit_target);
        destroy(f);
    }
    CHECK("malformed_targets_never_produce_a_submission");
    fixture_t *f = create();
    request(f, &f->body, 2, 2, 6);
    run(f, true);
    const uint64_t deadline = f->out.target.expires_us;
    f->now += STEP_US;
    request(f, &f->body, 1, 10, 9);
    run(f, true);
    assert(f->out.target_valid && f->out.target.expires_us == deadline && f->submits == 1);
    request(f, &f->body, 2, 1, 9);
    run(f, true);
    assert(f->out.target_valid && f->out.target.expires_us == deadline && f->submits == 1);
    CHECK("old_generation_or_sequence_cannot_replace_or_extend_current_target");
    request(f, &f->body, 2, 2, 6);
    f->body.target.expires_us = deadline + STEP_US;
    run(f, true);
    assert(!f->out.target_valid && f->out.state == APP_MOTION_INVALID);
    CHECK("same_sequence_with_mutated_lease_cancels_episode");
    destroy(f);
}

static void stops_and_guards(void)
{
    for (unsigned kind = 0; kind < 3; ++kind) {
        fixture_t *f = create();
        request(f, &f->body, 1, 1, 6);
        run(f, true);
        f->now += STEP_US;
        if (kind == 0) app_motion_arbiter_stop(f->owner, false, f->now);
        if (kind == 1) f->guard.motion_allowed = false;
        if (kind == 2) {
            assert(!app_motion_arbiter_update(f->owner, NULL, &f->attitude,
                &f->body, &f->follow, f->now, NULL));
        }
        run(f, true);
        assert(!f->out.target_valid && !f->out.prepared && f->cancels == 1);
        run(f, true);
        assert(f->cancels == 1);
        destroy(f);
    }
    CHECK("stop_permission_and_invalid_calls_withdraw_once_and_require_prepare");
    fixture_t *f = create();
    request(f, &f->body, 1, 1, 6);
    f->body.active = false;
    run(f, true);
    f->body.active = true;
    run(f, true);
    assert(!f->out.target_valid);
    CHECK("inactive_snapshot_closes_episode_even_before_first_target");
    destroy(f);
}

static void body_chain(void)
{
    body_fixture_t *b = fixture_create();
    fixture_t *f = create();
    for (unsigned step = 0; step <= 46; ++step) {
        f->now = START_US + step * 50000U;
        fixture_resolve(b, f->now, step ? APP_RESPONSE_EVENT_COUNT : APP_RESPONSE_EVENT_IDLE_LOOK, true);
        fixture_apply(b, f->now);
        f->body.generation = 1;
        f->body.active = b->output.target_valid;
        f->body.target = b->output.target;
        if (step == 15) f->guard.manual_source = APP_MOTION_PHONE;
        if (step == 18) f->guard.manual_source = APP_MOTION_NONE;
        run(f, true);
        if (step < 15) assert(f->out.target_valid);
        else assert(!f->out.target_valid);
    }
    assert(f->cancels == 1);
    CHECK("real_response_timeline_body_arbiter_and_f0_compose_with_no_replay");
    destroy(f);
    fixture_destroy(b);
}

static void configuration(void)
{
    app_motion_config_t config;
    app_motion_default_config(&config);
    app_motion_arbiter_handle_t owner = NULL;
    assert(!app_motion_arbiter_create(NULL, &owner));
    assert(!app_motion_arbiter_create(&config, NULL));
    config.stale_us = 0;
    assert(!app_motion_arbiter_create(&config, &owner) && !owner);
    app_motion_default_config(&config);
    config.max_tilt_deg = INFINITY;
    assert(!app_motion_arbiter_create(&config, &owner) && !owner);
    app_motion_arbiter_destroy(NULL);
    app_motion_arbiter_destroy(&owner);
    CHECK("invalid_configuration_and_null_lifecycle");
}

static void missed_deadline(void)
{
    fixture_t *f = create();
    request(f, &f->body, 1, 1, 6);
    run(f, true);
    for (unsigned i = 0; i < 4; ++i) {
        f->now += STEP_US;
        run(f, true);
    }
    f->now += STEP_US;
    request(f, &f->body, 1, 2, 8); /* New frame arrives after the old deadline. */
    run(f, true);
    assert(!f->out.target_valid && f->out.state == APP_MOTION_EXPIRED);
    f->now += STEP_US;
    request(f, &f->body, 1, 3, 8);
    run(f, true);
    assert(!f->out.target_valid);
    request(f, &f->body, 2, 1, 8);
    run(f, true);
    assert(f->out.target_valid);
    CHECK("late_new_frame_cannot_bridge_an_expired_action");
    destroy(f);
}

static void invalid_mode_and_stale_issue(void)
{
    fixture_t *f = create();
    request(f, &f->body, 1, 1, 6);
    run(f, true);
    f->now += STEP_US;
    assert(!app_motion_arbiter_prepare(f->owner, (app_motion_mode_t)99, f->now));
    run(f, true);
    assert(!f->out.prepared && !f->out.target_valid && f->out.cancel_target);
    destroy(f);
    f = create();
    f->now += STEP_US;
    request(f, &f->body, 1, 1, 6);
    run(f, true);
    f->now += STEP_US;
    request(f, &f->body, 1, 2, 6);
    f->body.target.issued_us -= STEP_US + 1;
    run(f, true);
    assert(!f->out.target_valid && f->out.state == APP_MOTION_INVALID);
    CHECK("invalid_prepare_and_backdated_sequence_close_motion");
    destroy(f);
}

static void explicit_height_contract(void)
{
    fixture_t *f=create();
    request(f,&f->body,1,1,10);
    f->body.height_target_valid=true;f->body.height_target_cm=25;
    run(f,true);assert(f->out.height_target_valid && f->out.height_target_cm==25);
    f->now+=STEP_US;f->body.height_target_cm=26;run(f,true);
    assert(!f->out.target_valid && !f->out.height_target_valid && f->out.state==APP_MOTION_INVALID);
    destroy(f);
    for(unsigned kind=0;kind<2;++kind) {
        f=create();f->now+=STEP_US;
        assert(app_motion_arbiter_prepare(f->owner,APP_MOTION_FOLLOW_MODE,f->now));
        f->now+=STEP_US;request(f,&f->follow,2,1,10);
        if(kind)f->follow.target.mode=APP_FLIGHT_EXPRESSIVE_HEADING;
        else {f->follow.height_target_valid=true;f->follow.height_target_cm=25;}
        run(f,true);assert(!f->out.target_valid && f->out.state==APP_MOTION_INVALID);
        destroy(f);
    }
    CHECK("height_goal_is_immutable_and_follow_cannot_select_expressive_controls");
}

int main(void)
{
    duplicate_and_expiry(); manual_and_pause(); emergency_stop(); source_switch();
    data_and_clock(); malformed_and_replay(); stops_and_guards(); body_chain(); configuration(); missed_deadline();
    invalid_mode_and_stale_issue();explicit_height_contract();
    puts("app_motion_arbiter: 18 behavioral groups passed (real C sources, preview-only)");
    return 0;
}
