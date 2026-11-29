// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "app_motor_control.h"
#include "app_motor_drv8833.h"
#include "app_motor_output_gate.h"
#include "app_motor_motion_core.h"

static inline bool app_motor_control_pulse_valid(int16_t duty)
{
    const int magnitude = duty < 0 ? -(int)duty : (int)duty;
    return magnitude >= (int)APP_MOTOR_CONTROL_DUTY_STEP &&
        magnitude <= (int)APP_MOTOR_CONTROL_MANUAL_MAX &&
        magnitude % (int)APP_MOTOR_CONTROL_DUTY_STEP == 0;
}

typedef struct app_motor_control_core {
    app_motor_motion_core_t motion;
    app_motor_safety_handle_t safety;
    app_motor_safety_snapshot_t snapshot;
    app_motor_drv8833_handle_t driver;
    app_motor_control_bench_snapshot_t bench;
    uint32_t pulse_received_ms;
    app_motor_control_manual_snapshot_t manual;
    uint32_t manual_received_ms;
    uint16_t manual_valid_for_ms;
    bool manual_command_active;
} app_motor_control_core_t;

void app_motor_control_core_stop(app_motor_control_core_t *core);
app_motor_control_result_t app_motor_control_core_manual_prepare(app_motor_control_core_t *core);
app_motor_control_result_t app_motor_control_core_manual_release(app_motor_control_core_t *core);
app_motor_control_result_t app_motor_control_core_manual_submit(app_motor_control_core_t *core,
    const app_motor_control_manual_command_t *command, uint32_t received_ms, uint32_t now_ms);
app_motor_control_result_t app_motor_control_core_configure(app_motor_control_core_t *core,
    const app_motor_control_mapping_t *mapping);
bool app_motor_control_mapping_valid(const app_motor_control_mapping_t *mapping);
void app_motor_control_core_manual_refresh(app_motor_control_core_t *core, uint32_t now_ms);

app_motor_control_result_t app_motor_control_core_init(app_motor_control_core_t *core,
                                                        uint32_t now_ms);
app_motor_control_result_t app_motor_control_core_apply(
    app_motor_control_core_t *core, app_motor_control_action_t action);
app_motor_control_result_t app_motor_control_core_submit(
    app_motor_control_core_t *core, const app_motor_safety_command_t *command,
    uint32_t received_ms);
app_motor_control_result_t app_motor_control_core_tick(app_motor_control_core_t *core,
                                                        uint32_t now_ms);
app_motor_control_result_t app_motor_control_core_pulse(app_motor_control_core_t *core,
    int16_t signed_permille, uint32_t received_ms, uint32_t now_ms);
app_motor_control_result_t app_motor_control_core_pulse_axis(app_motor_control_core_t *core,
    uint8_t axis, int16_t signed_permille, uint32_t received_ms, uint32_t now_ms);
void app_motor_control_core_deinit(app_motor_control_core_t *core);
