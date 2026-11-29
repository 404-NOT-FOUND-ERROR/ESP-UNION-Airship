// SPDX-License-Identifier: Apache-2.0
#include "app_motor_control_core.h"

#include <string.h>

#include "app_motor_output_gate.h"

void app_motor_control_core_stop(app_motor_control_core_t *core)
{
    if (core->motion.arbiter) {
        app_motion_arbiter_stop(core->motion.arbiter,false,core->motion.now_us);
        app_flight_cancel_target(core->motion.flight,core->motion.now_us);
    }
    core->motion.view.prepared=false;
    core->motion.view.height_holding=false;
    core->motion.view.lift_output=0;
    core->motion.height_target_initialized=false;
    core->motion.height_required=false;
    core->motion.height_external_active=false;
    (void)app_motor_safety_disarm(core->safety);
    if (app_motor_drv8833_stop(core->driver) != APP_MOTOR_DRV8833_OK)
        core->bench.fault = true;
    else {
        core->bench.applied = (app_motor_safety_motor_output_t) {0};
        memset(core->bench.applied_motor, 0, sizeof(core->bench.applied_motor));
        memset(core->manual.applied_motor, 0, sizeof(core->manual.applied_motor));
    }
    core->manual.enabled = false;
    core->manual.source = APP_MOTOR_CONTROL_SOURCE_NONE;
    core->manual_command_active = false;
    core->manual.sequence = 0;
    core->manual.age_ms = 0;
    core->manual.moving = false;
    if (++core->manual.epoch == 0) ++core->manual.epoch;
    memset(core->manual.requested, 0, sizeof(core->manual.requested));
    core->bench.enabled = false;
    core->bench.pulse_active = false;
    core->bench.pulse_permille = 0;
    core->bench.remaining_ms = 0;
}

app_motor_control_result_t app_motor_control_core_init(app_motor_control_core_t *core,
                                                        uint32_t now_ms)
{
    if (!core) {
        return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    }
    memset(core, 0, sizeof(*core));
    core->manual.epoch = now_ms;
    for (unsigned i = 0; i < 3; ++i) {
        core->manual.mapping.mix[i][i] = 1000;
        core->manual.mapping.limit[i] = APP_MOTOR_CONTROL_MANUAL_MAX;
    }
    if (app_motor_safety_create(&core->safety) != APP_MOTOR_SAFETY_OK) {
        return APP_MOTOR_CONTROL_NO_MEMORY;
    }
    if (app_motor_drv8833_create(&core->driver) != APP_MOTOR_DRV8833_OK) {
        app_motor_safety_destroy(&core->safety);
        return APP_MOTOR_CONTROL_NO_MEMORY;
    }
#ifndef ESP_PLATFORM
    core->bench.simulated = true;
#endif
    if (app_motor_safety_tick(core->safety, now_ms, &core->snapshot) != APP_MOTOR_SAFETY_OK) {
        app_motor_safety_destroy(&core->safety);
        app_motor_drv8833_destroy(&core->driver);
        return APP_MOTOR_CONTROL_INVALID_STATE;
    }
    if (!motor_motion_init(&core->motion)) {
        app_motor_safety_destroy(&core->safety);
        app_motor_drv8833_destroy(&core->driver);
        return APP_MOTOR_CONTROL_NO_MEMORY;
    }
    return APP_MOTOR_CONTROL_OK;
}

app_motor_control_result_t app_motor_control_core_apply(
    app_motor_control_core_t *core, app_motor_control_action_t action)
{
    if (!core || !core->safety) {
        return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    }

    app_motor_safety_result_t result;
    switch (action) {
    case APP_MOTOR_CONTROL_ACTION_BENCH_M1:
    case APP_MOTOR_CONTROL_ACTION_BENCH_M2:
    case APP_MOTOR_CONTROL_ACTION_BENCH_M3:
    case APP_MOTOR_CONTROL_ACTION_BENCH_ALL:
        app_motor_control_core_stop(core);
        core->bench.selected_axis = (uint8_t)(action - APP_MOTOR_CONTROL_ACTION_BENCH_M1);
        return APP_MOTOR_CONTROL_OK;
    case APP_MOTOR_CONTROL_ACTION_REMOTE_PREPARE: {
        if (core->bench.enabled || (core->manual.enabled &&
            core->manual.source != APP_MOTOR_CONTROL_SOURCE_PHONE &&
            core->manual.source != APP_MOTOR_CONTROL_SOURCE_AUTOMATIC)) return APP_MOTOR_CONTROL_INVALID_STATE;
        if (core->manual.source == APP_MOTOR_CONTROL_SOURCE_AUTOMATIC) app_motor_control_core_stop(core);
        const app_motor_control_result_t prepared = app_motor_control_core_manual_prepare(core);
        if (prepared == APP_MOTOR_CONTROL_OK)
            core->manual.source = APP_MOTOR_CONTROL_SOURCE_PHONE;
        return prepared;
    }
    case APP_MOTOR_CONTROL_ACTION_REMOTE_RELEASE:
        if (!core->manual.enabled || core->manual.source != APP_MOTOR_CONTROL_SOURCE_PHONE)
            return APP_MOTOR_CONTROL_INVALID_STATE;
        return app_motor_control_core_manual_release(core);
    case APP_MOTOR_CONTROL_ACTION_MANUAL_PREPARE:
        if (core->motion.view.environment.head_blocked) return APP_MOTOR_CONTROL_INVALID_STATE;
        if (core->manual.source == APP_MOTOR_CONTROL_SOURCE_AUTOMATIC) app_motor_control_core_stop(core);
        if (core->manual.enabled && core->manual.source != APP_MOTOR_CONTROL_SOURCE_TOUCH)
            return APP_MOTOR_CONTROL_INVALID_STATE;
        return app_motor_control_core_manual_prepare(core);
    case APP_MOTOR_CONTROL_ACTION_MANUAL_RELEASE:
        return app_motor_control_core_manual_release(core);
    case APP_MOTOR_CONTROL_ACTION_ARM:
        if (core->motion.view.environment.head_blocked) return APP_MOTOR_CONTROL_INVALID_STATE;
        if (core->bench.enabled || core->manual.enabled || core->bench.fault) return APP_MOTOR_CONTROL_INVALID_STATE;
        result = app_motor_safety_arm(core->safety);
        break;
    case APP_MOTOR_CONTROL_ACTION_DISARM:
        app_motor_control_core_stop(core);
        result = app_motor_safety_disarm(core->safety);
        break;
    case APP_MOTOR_CONTROL_ACTION_ESTOP:
        app_motor_control_core_stop(core);
        result = app_motor_safety_latch_emergency_stop(core->safety);
        break;
    case APP_MOTOR_CONTROL_ACTION_CLEAR_ESTOP:
        if (core->bench.enabled || core->manual.enabled) return APP_MOTOR_CONTROL_INVALID_STATE;
        result = app_motor_safety_clear_emergency_stop(core->safety);
        break;
    case APP_MOTOR_CONTROL_ACTION_BENCH_PREPARE:
        if (core->motion.view.environment.head_blocked) return APP_MOTOR_CONTROL_INVALID_STATE;
        if (core->bench.enabled) return APP_MOTOR_CONTROL_OK;
        app_motor_control_core_stop(core);
        if (core->bench.fault) {
            ++core->bench.rejected_requests;
            return APP_MOTOR_CONTROL_INVALID_STATE;
        }
        (void)app_motor_safety_disarm(core->safety);
        result = app_motor_safety_arm(core->safety);
        if (result != APP_MOTOR_SAFETY_OK) {
            ++core->bench.rejected_requests;
            return APP_MOTOR_CONTROL_INVALID_STATE;
        }
        if (app_motor_drv8833_start(core->driver) != APP_MOTOR_DRV8833_OK) {
            app_motor_control_core_stop(core);
            core->bench.fault = true;
            return APP_MOTOR_CONTROL_INVALID_STATE;
        }
        core->bench.enabled = true;
        break;
    default:
        return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    }
    return result == APP_MOTOR_SAFETY_OK ? APP_MOTOR_CONTROL_OK : APP_MOTOR_CONTROL_INVALID_STATE;
}

app_motor_control_result_t app_motor_control_core_tick(app_motor_control_core_t *core,
                                                        uint32_t now_ms)
{
    if (!core || !core->safety) {
        return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    }
    if (core->manual_command_active &&
        now_ms - core->manual_received_ms >= core->manual_valid_for_ms) {
        app_motor_control_core_stop(core);
        core->manual.timed_out = true;
    }
    if (core->bench.pulse_active) {
        const uint32_t age = now_ms - core->pulse_received_ms;
        if (age >= APP_MOTOR_SAFETY_COMMAND_TIMEOUT_MS) {
            /* A delayed owner must require preparation again, not resume a pulse. */
            app_motor_control_core_stop(core);
        } else if (age >= APP_MOTOR_CONTROL_BENCH_PULSE_MS) {
            (void)app_motor_safety_disarm(core->safety);
            (void)app_motor_safety_arm(core->safety);
            core->bench.pulse_active = false;
            core->bench.pulse_permille = 0;
            core->bench.remaining_ms = 0;
            ++core->bench.completed_pulses;
        } else {
            core->bench.remaining_ms = (uint16_t)(APP_MOTOR_CONTROL_BENCH_PULSE_MS - age);
        }
    }
    if (app_motor_safety_tick(core->safety, now_ms, &core->snapshot) != APP_MOTOR_SAFETY_OK)
        return APP_MOTOR_CONTROL_INVALID_STATE;
    app_motor_output_gate_plan_t plan;
    const app_motor_output_gate_result_t gate = app_motor_output_gate_build(&core->snapshot, &plan);
    if ((core->bench.enabled || core->manual.enabled) && (gate != APP_MOTOR_OUTPUT_GATE_OK || !core->snapshot.armed ||
        app_motor_drv8833_apply(core->driver, &plan) != APP_MOTOR_DRV8833_OK)) {
        app_motor_control_core_stop(core);
        core->bench.fault = true;
        (void)app_motor_safety_tick(core->safety, now_ms, &core->snapshot);
        app_motor_control_core_manual_refresh(core, now_ms);
        return APP_MOTOR_CONTROL_INVALID_STATE;
    }
    if (core->manual.enabled)
        memcpy(core->manual.applied_motor, plan.motor, sizeof(core->manual.applied_motor));
    if (core->bench.enabled) {
        memcpy(core->bench.applied_motor, plan.motor, sizeof(core->bench.applied_motor));
        const unsigned axis = core->bench.selected_axis == APP_MOTOR_CONTROL_BENCH_ALL ?
            0U : core->bench.selected_axis;
        core->bench.applied = plan.motor[axis];
    }
    app_motor_control_core_manual_refresh(core, now_ms);
    return gate == APP_MOTOR_OUTPUT_GATE_OK ? APP_MOTOR_CONTROL_OK : APP_MOTOR_CONTROL_INVALID_STATE;
}

app_motor_control_result_t app_motor_control_core_pulse(app_motor_control_core_t *core,
    int16_t signed_permille, uint32_t received_ms, uint32_t now_ms)
{
    return app_motor_control_core_pulse_axis(core, 0U, signed_permille, received_ms, now_ms);
}

app_motor_control_result_t app_motor_control_core_pulse_axis(app_motor_control_core_t *core,
    uint8_t axis, int16_t signed_permille, uint32_t received_ms, uint32_t now_ms)
{
    if (!core || !core->safety) return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    if (axis > APP_MOTOR_CONTROL_BENCH_ALL) return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    if (!app_motor_control_pulse_valid(signed_permille))
        return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    if (axis != core->bench.selected_axis || !core->bench.enabled || core->bench.fault || core->bench.pulse_active ||
        now_ms - received_ms >= APP_MOTOR_CONTROL_BENCH_PULSE_MS) {
        ++core->bench.rejected_requests;
        return APP_MOTOR_CONTROL_INVALID_STATE;
    }
    app_motor_safety_command_t command = {0};
    for (unsigned i = 0; i < APP_MOTOR_SAFETY_AXIS_COUNT; ++i)
        if (axis == APP_MOTOR_CONTROL_BENCH_ALL || axis == i)
            command.axis[i] = signed_permille;
    if (app_motor_safety_submit(core->safety, &command, received_ms) != APP_MOTOR_SAFETY_OK) {
        app_motor_control_core_stop(core);
        return APP_MOTOR_CONTROL_INVALID_STATE;
    }
    core->pulse_received_ms = received_ms;
    core->bench.pulse_active = true;
    core->bench.pulse_permille = signed_permille;
    core->bench.remaining_ms = (uint16_t)(APP_MOTOR_CONTROL_BENCH_PULSE_MS - (now_ms-received_ms));
    return APP_MOTOR_CONTROL_OK;
}

app_motor_control_result_t app_motor_control_core_submit(
    app_motor_control_core_t *core, const app_motor_safety_command_t *command,
    uint32_t received_ms)
{
    if (!core || !core->safety || !command) {
        return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    }
    /* Preserve the legacy virtual API; explicit bench/manual modes own the HAL. */
    if (core->bench.enabled || core->manual.enabled) {
        ++core->bench.rejected_requests;
        return APP_MOTOR_CONTROL_INVALID_STATE;
    }
    return app_motor_safety_submit(core->safety, command, received_ms) == APP_MOTOR_SAFETY_OK ?
           APP_MOTOR_CONTROL_OK : APP_MOTOR_CONTROL_INVALID_STATE;
}

void app_motor_control_core_deinit(app_motor_control_core_t *core)
{
    if (core && core->safety) {
        app_motor_control_core_stop(core);
        (void)app_motor_safety_tick(core->safety, 0, &core->snapshot);
        (void)app_motor_safety_destroy(&core->safety);
        app_motor_drv8833_destroy(&core->driver);
        motor_motion_deinit(&core->motion);
    }
}
