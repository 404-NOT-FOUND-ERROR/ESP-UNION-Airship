// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "app_motor_control.h"
#include "app_motion_arbiter.h"
#include "app_motion_profile.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    bool head_blocked, altitude_sensor_ready, altitude_valid;
    uint64_t sampled_us;
    float altitude_cm, vertical_speed_cm_s;
    float head_pitch_deg; /* Settled, calibrated joint pose; zero for fixed head. */
} app_motor_environment_t;

typedef struct {
    bool (*read)(void *context, app_imu_snapshot_t *out);
    void *context; /* Borrowed, outlives motor worker. Nonblocking snapshot read only. */
    bool (*read_environment)(void *context, app_motor_environment_t *out);
} app_motor_motion_sensor_t;

typedef struct {
    uint32_t epoch; /* Motor ownership token, from read_motion(). */
    uint64_t issued_us; /* Original UI heartbeat, same monotonic origin as IMU. */
    bool pause;
    bool follow_mode; /* The single request is interpreted as body or follow. */
    app_motion_request_t request; /* Copied candidate, including original expiry. */
} app_motor_motion_command_t;

typedef enum {
    APP_MOTOR_MOTION_STOP_NONE,
    APP_MOTOR_MOTION_STOP_HEARTBEAT,
    APP_MOTOR_MOTION_STOP_ATTITUDE,
    APP_MOTOR_MOTION_STOP_TILT, APP_MOTOR_MOTION_STOP_HEAD,
    APP_MOTOR_MOTION_STOP_HEIGHT,
} app_motor_motion_stop_reason_t;

typedef struct {
    bool prepared, timed_out;
    app_motor_motion_stop_reason_t stop_reason;
    uint32_t stop_heartbeat_age_us; /* Captured at stop, not a renewed lease. */
    uint32_t epoch;
    app_motion_profile_t profile;
    app_flight_snapshot_t attitude;
    app_motion_snapshot_t arbitration;
    app_flight_preview_t correction;
    app_motor_environment_t environment;
    bool height_holding;
    float height_target_cm, height_error_cm;
    int16_t lift_output;
} app_motor_motion_snapshot_t;

/* Bind once before starting UI callers; callback context must outlive destroy(). */
app_motor_control_result_t app_motor_motion_bind_sensor(app_motor_control_handle_t handle,
    const app_motor_motion_sensor_t *sensor);
/* Configuration is a priority stop; success means queued. Read back before preparing. */
app_motor_control_result_t app_motor_motion_configure(app_motor_control_handle_t handle,
    const app_motion_profile_t *profile);
/* Epoch-checked preparation cannot take control from touch/phone or a newer session. */
app_motor_control_result_t app_motor_motion_prepare(app_motor_control_handle_t handle, uint32_t epoch);
/* Source- and epoch-scoped stop. Late automatic stops cannot cancel new manual control. */
app_motor_control_result_t app_motor_motion_stop(app_motor_control_handle_t handle, uint32_t epoch);
app_motor_control_result_t app_motor_motion_submit(app_motor_control_handle_t handle,
    const app_motor_motion_command_t *command);
app_motor_control_result_t app_motor_motion_read(app_motor_control_handle_t handle,
    app_motor_motion_snapshot_t *out);

#ifdef __cplusplus
}
#endif
