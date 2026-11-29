// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "app_flight.h"

typedef enum {
    APP_BODY_ACT_LOOK, APP_BODY_ACT_SWAY, APP_BODY_ACT_BUBBLE, APP_BODY_ACT_PEEK,
    APP_BODY_ACT_COUNT
} app_body_act_t;
typedef enum {
    APP_BODY_ACT_IDLE, APP_BODY_ACT_RUNNING, APP_BODY_ACT_COMPLETE,
    APP_BODY_ACT_CANCELLED, APP_BODY_ACT_DATA, APP_BODY_ACT_TIMEOUT
} app_body_act_state_t;
typedef struct {
    const app_flight_snapshot_t *attitude; /* Borrowed for this call only. */
    bool allowed, height_valid;
    uint64_t height_sample_us;
    float height_cm, vertical_speed_cm_s;
} app_body_act_input_t;
typedef struct {
    app_body_act_state_t state;
    app_body_act_t action;
    uint8_t stage;
    bool active, yaw_enabled, height_enabled;
    float yaw_deg, height_cm;
    const char *emote; /* Immutable catalog name, lifetime of the program. */
} app_body_act_output_t;
typedef struct {
    app_body_act_output_t view;
    uint32_t flight_epoch;
    uint64_t started_us, stage_us, last_us, stable_us, last_arrival_sample_us;
    float anchor_yaw, anchor_height;
    int8_t direction;
} app_body_choreography_t;

/* One serialized caller owns this allocation-free state; units are deg/cm/us.
 * Only feedback advances movement stages. No motor/servo calls or auto-rearm. */
bool app_body_choreography_start(app_body_choreography_t *, app_body_act_t, bool mirror,
    const app_body_act_input_t *, uint64_t now_us);
void app_body_choreography_tick(app_body_choreography_t *, const app_body_act_input_t *, uint64_t now_us);
void app_body_choreography_cancel(app_body_choreography_t *);
