// SPDX-License-Identifier: Apache-2.0
#include "app_motion_arbiter.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

#define ORIGIN_US 1000000U
#define PERIOD_US 20000U
#define DURATION_MS 3000U

typedef struct {
    app_motion_arbiter_handle_t owner;
    app_flight_handle_t flight;
    app_motion_guard_t guard;
    app_motion_request_t body, follow;
    app_motion_snapshot_t output;
    app_flight_snapshot_t attitude;
    app_flight_preview_t preview;
    app_imu_snapshot_t sample;
} trace_t;

static void target(trace_t *t, app_motion_request_t *r, uint64_t generation,
    uint64_t now_us, uint32_t elapsed_ms, float heading)
{
    *r = (app_motion_request_t) {
        .active = true, .generation = generation,
        .target = {.mode = APP_FLIGHT_HEADING, .epoch = t->attitude.epoch,
            .sequence = elapsed_ms / 20U + 1, .issued_us = now_us,
            .expires_us = now_us + 100000U, .value = heading, .limit_permille = 150},
    };
}

static void scenario(unsigned id)
{
    trace_t *t = calloc(1, sizeof(*t));
    assert(t);
    app_motion_config_t config;
    app_motion_default_config(&config);
    assert(app_motion_arbiter_create(&config, &t->owner));
    app_flight_config_t flight;
    app_flight_default_config(&flight);
    assert(app_flight_create(&flight, &t->flight));
    t->guard.motion_allowed = true;
    t->sample = (app_imu_snapshot_t) {
        .valid = true, .state = APP_IMU_RUNNING, .accel_g = {0, 0, 1},
    };
    assert(app_motion_arbiter_prepare(t->owner,
        id == 2 ? APP_MOTION_FOLLOW_MODE : APP_MOTION_BODY_MODE, ORIGIN_US));
    for (uint32_t ms = 0; ms <= DURATION_MS; ms += 20U) {
        const uint64_t now = ORIGIN_US + (uint64_t)ms * 1000U;
        t->sample.timestamp_us = now;
        (void)app_flight_update(t->flight, &t->sample, now);
        assert(app_flight_read(t->flight, now, &t->attitude));
        /* Deterministic input candidates, not measured airframe motion. */
        target(t, &t->body, ms >= 2300 ? 2 : 1, now, ms,
            ms < 600 ? 6 : ms < 1200 ? -6 : 4);
        target(t, &t->follow, ms >= 2300 ? 3 : ms >= 1000 ? 2 : 1, now, ms, -12);
        t->guard.manual_source = APP_MOTION_NONE;
        t->guard.pause_automatic = false;
        if (id == 0 && ms >= 800 && ms < 1400) t->guard.manual_source = APP_MOTION_PHONE;
        if (id == 1 && ms >= 800 && ms < 1400) t->guard.pause_automatic = true;
        if (id == 2 && ms >= 800 && ms < 2300) t->follow.active = false;
        if (id == 3) {
            if (ms == 800) app_motion_arbiter_stop(t->owner, true, now);
            if (ms == 1400) assert(app_motion_arbiter_clear(t->owner, now));
            if (ms == 1800) assert(app_motion_arbiter_prepare(t->owner, APP_MOTION_BODY_MODE, now));
        }
        if (id == 4 && ms >= 800 && ms < 1400) t->attitude.valid = false;
        if (id == 5) {
            if (ms == 800) assert(app_motion_arbiter_prepare(t->owner, APP_MOTION_FOLLOW_MODE, now));
            if (ms == 1800) assert(app_motion_arbiter_prepare(t->owner, APP_MOTION_BODY_MODE, now));
        }
        if (id == 6 && ms >= 800 && ms < 2300) {
            t->body.target.sequence = 40;
            t->body.target.issued_us = ORIGIN_US + 780000U;
            t->body.target.expires_us = ORIGIN_US + 880000U;
            t->body.target.value = -6;
        }
        assert(app_motion_arbiter_update(t->owner, &t->guard, &t->attitude,
            &t->body, &t->follow, now, &t->output));
        assert(!(t->output.submit_target && t->output.cancel_target));
        if (t->output.cancel_target) app_flight_cancel_target(t->flight, now);
        if (t->output.submit_target) assert(app_flight_set_target(t->flight, &t->output.target, now));
        assert(app_flight_preview(t->flight, now, &t->preview));
        if (!t->output.target_valid) assert(t->preview.yaw_permille == 0);
        printf("%u,%u,%s,%s,%d,%d,%d,%d,%d,%.3f,%.3f,%llu,%llu,%llu\n", id, ms,
            app_motion_state_name(t->output.state), app_motion_source_name(t->output.source),
            t->output.target_valid, t->output.submit_target, t->output.cancel_target,
            t->output.prepared, t->output.emergency_stop, t->output.target.value,
            t->preview.yaw_permille, (unsigned long long)t->output.target.sequence,
            (unsigned long long)t->output.target.issued_us,
            (unsigned long long)t->output.target.expires_us);
    }
    app_motion_arbiter_destroy(&t->owner);
    app_flight_destroy(&t->flight);
    free(t);
}

int main(void)
{
    puts("scenario,ms,state,source,valid,submit,cancel,prepared,estop,heading,correction,sequence,issued_us,expires_us");
    for (unsigned i = 0; i < 7; ++i) scenario(i);
    return 0;
}
