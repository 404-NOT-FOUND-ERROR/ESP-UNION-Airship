// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "app_body_response.h"
#include <assert.h>
#include <stdlib.h>

/* Host-only fixtures own their large buffers on the heap. */
typedef struct {
    app_response_t response;
    app_response_context_t context;
    app_response_snapshot_t selected;
    app_body_response_t body;
    app_body_response_snapshot_t output;
    app_flight_handle_t flight;
    app_flight_snapshot_t attitude;
    app_flight_preview_t preview;
    app_imu_snapshot_t sample;
    uint32_t event_sequence;
    uint64_t submitted_sequence;
} body_fixture_t;

static body_fixture_t *fixture_create(void)
{
    body_fixture_t *f = calloc(1, sizeof(*f));
    assert(f);
    app_body_response_config_t body_config;
    app_body_response_default_config(&body_config);
    assert(app_body_response_init(&f->body, &body_config));
    assert(app_response_init(&f->response));
    app_flight_config_t flight_config;
    app_flight_default_config(&flight_config);
    assert(app_flight_create(&flight_config, &f->flight));
    f->context.home = true;
    f->context.voice_generation = 1;
    f->context.companion = (app_companion_state_snapshot_t){
        .mode = APP_COMPANION_MODE_TETHERED, .motion_allowed = true,
        .expression = APP_COMPANION_EXPRESSION_DOCKED, .action_epoch = 1,
    };
    f->sample = (app_imu_snapshot_t){
        .state = APP_IMU_RUNNING, .valid = true, .accel_g = {0, 0, 1},
    };
    return f;
}

static void fixture_resolve(body_fixture_t *f, uint64_t now_us,
    app_response_event_kind_t event, bool sample)
{
    if (sample) {
        f->sample.timestamp_us = now_us;
        (void)app_flight_update(f->flight, &f->sample, now_us);
    }
    assert(app_flight_read(f->flight, now_us, &f->attitude));
    const uint32_t ms = (uint32_t)(now_us / 1000U);
    app_response_event_t input = {
        .kind = event, .sequence = ++f->event_sequence, .occurred_at_ms = ms,
        .action_epoch = f->context.companion.action_epoch,
        .voice_generation = f->context.voice_generation,
    };
    assert(app_response_update(&f->response, &f->context,
        event == APP_RESPONSE_EVENT_COUNT ? NULL : &input, ms, &f->selected));
    assert(app_body_response_update(&f->body, &f->response, &f->selected,
        &f->context.companion, &f->attitude, now_us, &f->output));
}

static void fixture_apply(body_fixture_t *f, uint64_t now_us)
{
    if (f->output.target_valid) {
        if (f->submitted_sequence != f->output.target.sequence) {
            assert(app_flight_set_target(f->flight, &f->output.target, now_us));
            f->submitted_sequence = f->output.target.sequence;
        }
    } else app_flight_cancel_target(f->flight, now_us);
    assert(app_flight_preview(f->flight, now_us, &f->preview));
}

static void fixture_destroy(body_fixture_t *f)
{
    app_flight_destroy(&f->flight);
    free(f);
}
