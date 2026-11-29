// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "app_imu_types.h"

#define APP_FLIGHT_OUTPUT_MAX 1000U

/* Single-caller, portable F0 estimator. Body FRD: forward, right, down.
 * Quaternion (w,x,y,z) maps body FRD to world NED; positive yaw turns right.
 * All time values use the same monotonic microsecond clock as app_imu. */
typedef struct app_flight *app_flight_handle_t;

typedef enum {
    APP_FLIGHT_WAITING, APP_FLIGHT_READY, APP_FLIGHT_INVALID,
    APP_FLIGHT_STALE, APP_FLIGHT_GAP, APP_FLIGHT_TIME_ORDER,
} app_flight_state_t;

typedef enum {
    APP_FLIGHT_ACCEPTED, APP_FLIGHT_DUPLICATE, APP_FLIGHT_REJECTED,
} app_flight_update_t;

typedef struct {
    float sensor_to_body[3][3]; // Proper orthonormal rotation, determinant +1.
    float neutral_roll_deg, neutral_pitch_deg; // Accepted installation roll +/-90, pitch +/-75.
    float gyro_bias_dps[3];     // Sensor frame; default zero, not auto-calibrated.
    float beta;                 // Madgwick gradient gain, rad/s; 0..1.
    float gravity_min_g, gravity_max_g; // Trusted specific-force norm, g.
    uint32_t stale_us, max_gap_us;      // 1..100000 us.
    float heading_gain;        // Requested degrees/s per degree error.
    float rate_gain;           // Preview permille per degree/s error.
    float max_rate_dps, max_output_permille, max_tilt_deg;
} app_flight_config_t;

typedef struct {
    app_flight_state_t state;
    bool valid, gravity_used, heading_valid;
    uint32_t epoch;             // Changes on each new continuity anchor.
    uint64_t timestamp_us, updates;
    uint32_t age_us;
    float dt_s, quaternion[4];
    float accel_body_g[3], gyro_body_dps[3];
    float roll_deg, pitch_deg, yaw_deg, yaw_rate_dps;
} app_flight_snapshot_t;

typedef enum { APP_FLIGHT_RATE, APP_FLIGHT_HEADING, APP_FLIGHT_EXPRESSIVE_HEADING } app_flight_mode_t;
typedef struct {
    app_flight_mode_t mode;
    uint32_t epoch;
    uint64_t sequence;          // Strictly increasing across cancels/reanchors.
    uint64_t issued_us, expires_us; // Explicit lease, at most 250 ms.
    float value;                // RATE: deg/s; HEADING: relative degrees.
    float limit_permille;       // 0..configured cap; remains a preview.
} app_flight_target_t;

typedef enum {
    APP_FLIGHT_PREVIEW_IDLE, APP_FLIGHT_PREVIEW_READY,
    APP_FLIGHT_PREVIEW_EXPIRED, APP_FLIGHT_PREVIEW_DATA,
    APP_FLIGHT_PREVIEW_TILT, APP_FLIGHT_PREVIEW_STOPPED,
} app_flight_preview_state_t;
typedef struct {
    app_flight_preview_state_t state;
    float heading_error_deg, desired_rate_dps, yaw_permille;
    uint64_t sequence, expires_us;
} app_flight_preview_t;

void app_flight_default_config(app_flight_config_t *config);
bool app_flight_create(const app_flight_config_t *config, app_flight_handle_t *out);
void app_flight_destroy(app_flight_handle_t *handle);
app_flight_update_t app_flight_update(app_flight_handle_t handle,
                                     const app_imu_snapshot_t *sample, uint64_t now_us);
bool app_flight_read(app_flight_handle_t handle, uint64_t now_us,
                     app_flight_snapshot_t *out);
/* Stationary pitch joint relative to the accepted mount, degrees, -15..15.
 * Change only while propulsion is disarmed; reanchors continuity on next sample. */
bool app_flight_set_head_pitch(app_flight_handle_t handle,float degrees);
bool app_flight_set_target(app_flight_handle_t handle,
                           const app_flight_target_t *target, uint64_t now_us);
void app_flight_cancel_target(app_flight_handle_t handle, uint64_t now_us);
bool app_flight_preview(app_flight_handle_t handle, uint64_t now_us,
                        app_flight_preview_t *out);
