// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "app_motor_motion.h"

typedef struct {
    app_flight_handle_t flight;
    app_motion_arbiter_handle_t arbiter;
    app_motor_motion_snapshot_t view;
    app_motor_motion_command_t input;
    app_imu_snapshot_t sample;
    app_flight_config_t flight_config;
    uint64_t now_us;
    uint64_t height_updated_us;
    float height_anchor_cm;
    bool height_target_initialized;
    bool height_required;
    bool height_external_active;
} app_motor_motion_core_t;

struct app_motor_control_core;
bool motor_motion_init(app_motor_motion_core_t *motion);
void motor_motion_deinit(app_motor_motion_core_t *motion);
bool motor_motion_configure(struct app_motor_control_core *core, const app_motion_profile_t *profile);
bool motor_motion_prepare(struct app_motor_control_core *core, uint32_t epoch, uint64_t now_us);
void motor_motion_stop(struct app_motor_control_core *core, uint32_t epoch);
bool motor_motion_submit(struct app_motor_control_core *core, const app_motor_motion_command_t *command,
    uint64_t now_us);
void motor_motion_sample(struct app_motor_control_core *core, const app_imu_snapshot_t *sample, uint64_t now_us);
void motor_motion_tick(struct app_motor_control_core *core, uint64_t now_us);
