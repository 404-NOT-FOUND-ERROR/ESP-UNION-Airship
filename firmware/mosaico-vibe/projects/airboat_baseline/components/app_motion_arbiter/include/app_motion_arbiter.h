// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "app_flight.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct app_motion_arbiter *app_motion_arbiter_handle_t;
typedef enum { APP_MOTION_BODY_MODE, APP_MOTION_FOLLOW_MODE } app_motion_mode_t;
typedef enum {
    APP_MOTION_NONE, APP_MOTION_BODY, APP_MOTION_FOLLOW,
    APP_MOTION_TOUCH, APP_MOTION_PHONE,
} app_motion_source_t;
typedef enum {
    APP_MOTION_DISARMED, APP_MOTION_ACTIVE, APP_MOTION_MANUAL,
    APP_MOTION_PAUSED, APP_MOTION_ESTOP, APP_MOTION_DATA,
    APP_MOTION_EXPIRED, APP_MOTION_BLOCKED, APP_MOTION_CLOCK,
    APP_MOTION_INVALID, APP_MOTION_SEQUENCE,
} app_motion_state_t;

typedef struct {
    uint32_t lease_us; /**< 1..250000 us, original request lifetime. */
    uint32_t stale_us; /**< 1..100000 us, maximum attitude age (exclusive). */
    float max_tilt_deg; /**< 0 < limit <= 60 degrees. */
    float max_rate_dps; /**< 0 < limit <= 45 deg/s; target and measured body-axis rates. */
    float limit_permille; /**< 0 < preview cap <= 1000. */
} app_motion_config_t;

typedef struct {
    uint64_t generation; /**< Nonzero increasing episode, source-local and boot-local. */
    bool active;
    app_flight_target_t target; /**< Source-local sequence; original timestamps. */
    int16_t lift_permille, thrust_permille; /**< Body-only -1000..1000; share target identity/expiry. */
    bool height_target_valid; /**< Body choreography only; same original lease as yaw. */
    float height_target_cm; /**< Absolute in the current pressure session's relative frame. */
} app_motion_request_t;

typedef struct {
    bool emergency_stop, motion_allowed, pause_automatic;
    app_motion_source_t manual_source; /**< NONE, TOUCH or PHONE; even while not moving. */
} app_motion_guard_t;

typedef struct {
    app_motion_state_t state;
    app_motion_source_t source;
    app_motion_mode_t mode;
    bool prepared, emergency_stop, target_valid;
    bool submit_target, cancel_target; /**< Consume once, in this serialized call. */
    uint64_t generation, source_sequence;
    app_flight_target_t target; /**< Globally sequenced target; still preview-only. */
    int16_t lift_permille, thrust_permille; /**< Zero whenever target_valid is false. */
    bool height_target_valid;
    float height_target_cm;
} app_motion_snapshot_t;

void app_motion_default_config(app_motion_config_t *config);
bool app_motion_arbiter_create(const app_motion_config_t *config,
    app_motion_arbiter_handle_t *out);
void app_motion_arbiter_destroy(app_motion_arbiter_handle_t *owner);
/** Prepare one automatic mode. Blocks observed episodes; needs a new episode. */
bool app_motion_arbiter_prepare(app_motion_arbiter_handle_t owner,
    app_motion_mode_t mode, uint64_t now_us);
/** Stop closes preparation; emergency stop remains latched until explicit clear. */
void app_motion_arbiter_stop(app_motion_arbiter_handle_t owner,
    bool emergency_stop, uint64_t now_us);
/** Clear returns to disarmed. Preparation and a new source episode follow. */
bool app_motion_arbiter_clear(app_motion_arbiter_handle_t owner, uint64_t now_us);
/** One caller owns all APIs and the same F0 estimator. No target/motor calls here.
 * Pass both source snapshots on every tick, including inactive generations.
 * false denotes invalid arguments; owned output is withdrawn (out may diagnose it).
 * See README for result/submit/cancel ownership and timing rules. */
bool app_motion_arbiter_update(app_motion_arbiter_handle_t owner,
    const app_motion_guard_t *guard, const app_flight_snapshot_t *attitude,
    const app_motion_request_t *body, const app_motion_request_t *follow,
    uint64_t now_us, app_motion_snapshot_t *out);
const char *app_motion_state_name(app_motion_state_t state);
const char *app_motion_source_name(app_motion_source_t source);

#ifdef __cplusplus
}
#endif
