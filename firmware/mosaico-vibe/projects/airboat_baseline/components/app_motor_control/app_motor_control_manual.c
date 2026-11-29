// SPDX-License-Identifier: Apache-2.0
#include "app_motor_control_core.h"
#include <string.h>

_Static_assert(APP_MOTOR_CONTROL_MANUAL_MAX == APP_MOTOR_DRV8833_BENCH_MAX,
    "Manual and physical driver limits must agree");

bool app_motor_control_mapping_valid(const app_motor_control_mapping_t *m)
{
    if (!m) return false;
    for (unsigned i = 0; i < 3; ++i) {
        if (m->limit[i] > APP_MOTOR_CONTROL_MANUAL_MAX || m->minimum[i] > m->limit[i]) return false;
        for (unsigned j = 0; j < 3; ++j)
            if (m->mix[i][j] < -1000 || m->mix[i][j] > 1000) return false;
    }
    return true;
}

app_motor_control_result_t app_motor_control_core_configure(app_motor_control_core_t *c,
    const app_motor_control_mapping_t *m)
{
    if (!c || !app_motor_control_mapping_valid(m)) return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    app_motor_control_core_stop(c);
    c->manual.mapping = *m;
    return APP_MOTOR_CONTROL_OK;
}

app_motor_control_result_t app_motor_control_core_manual_prepare(app_motor_control_core_t *c)
{
    if (c->motion.view.environment.head_blocked) return APP_MOTOR_CONTROL_INVALID_STATE;
    if (c->manual.enabled) return APP_MOTOR_CONTROL_OK;
    app_motor_control_core_stop(c);
    if (c->bench.fault || app_motor_safety_arm(c->safety) != APP_MOTOR_SAFETY_OK)
        return APP_MOTOR_CONTROL_INVALID_STATE;
    if (app_motor_drv8833_start(c->driver) != APP_MOTOR_DRV8833_OK) {
        app_motor_control_core_stop(c);
        c->bench.fault = true;
        return APP_MOTOR_CONTROL_INVALID_STATE;
    }
    c->manual.enabled = true;
    c->manual.source = APP_MOTOR_CONTROL_SOURCE_TOUCH;
    c->manual.timed_out = false;
    return APP_MOTOR_CONTROL_OK;
}

app_motor_control_result_t app_motor_control_core_manual_release(app_motor_control_core_t *c)
{
    if (!c->manual.enabled) return APP_MOTOR_CONTROL_OK;
    (void)app_motor_safety_disarm(c->safety);
    const app_motor_output_gate_plan_t zero = {0};
    /* Keep the PWM resource claim; release must not reinitialize the shared 3V rail. */
    if (app_motor_drv8833_apply(c->driver, &zero) != APP_MOTOR_DRV8833_OK ||
        app_motor_safety_arm(c->safety) != APP_MOTOR_SAFETY_OK) {
        app_motor_control_core_stop(c);
        c->bench.fault = true;
        return APP_MOTOR_CONTROL_INVALID_STATE;
    }
    c->manual_command_active = false;
    c->manual.sequence = 0;
    c->manual.age_ms = 0;
    c->manual.moving = false;
    if (++c->manual.epoch == 0) ++c->manual.epoch;
    memset(c->manual.requested, 0, sizeof(c->manual.requested));
    memset(c->manual.applied_motor, 0, sizeof(c->manual.applied_motor));
    return APP_MOTOR_CONTROL_OK;
}

app_motor_control_result_t app_motor_control_core_manual_submit(app_motor_control_core_t *c,
    const app_motor_control_manual_command_t *p, uint32_t received_ms, uint32_t now_ms)
{
    if (!c || !p) return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    if (!p->sequence || !p->valid_for_ms || p->valid_for_ms > APP_MOTOR_SAFETY_COMMAND_TIMEOUT_MS)
        return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    for (unsigned i = 0; i < 3; ++i)
        if (p->axis[i] < -1000 || p->axis[i] > 1000) return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    const uint32_t delta = p->sequence - c->manual.sequence;
    if (!c->manual.enabled || c->bench.fault || p->source != c->manual.source ||
        p->epoch != c->manual.epoch || !delta || delta >= 0x80000000U) {
        ++c->manual.rejected_requests;
        return APP_MOTOR_CONTROL_INVALID_STATE;
    }
    /* Check the previous lease at execution time before accepting a renewal. */
    if (now_ms - received_ms >= p->valid_for_ms || (c->manual_command_active &&
        now_ms - c->manual_received_ms >= c->manual_valid_for_ms)) {
        app_motor_control_core_stop(c);
        c->manual.timed_out = true;
        ++c->manual.rejected_requests;
        return APP_MOTOR_CONTROL_INVALID_STATE;
    }
    app_motor_safety_command_t output = {0};
    for (unsigned i = 0; i < 3; ++i) {
        int32_t value = 0;
        for (unsigned j = 0; j < 3; ++j)
            value += (int32_t)c->manual.mapping.mix[i][j] * p->axis[j];
        value /= 1000;
        const int sign = value < 0 ? -1 : 1;
        uint32_t magnitude = (uint32_t)(value < 0 ? -value : value);
        if (magnitude && magnitude < c->manual.mapping.minimum[i]) magnitude = c->manual.mapping.minimum[i];
        if (magnitude > c->manual.mapping.limit[i]) magnitude = c->manual.mapping.limit[i];
        output.axis[i] = (int16_t)(sign * (int32_t)magnitude);
    }
    if (app_motor_safety_submit(c->safety, &output, received_ms) != APP_MOTOR_SAFETY_OK) {
        app_motor_control_core_stop(c);
        return APP_MOTOR_CONTROL_INVALID_STATE;
    }
    c->manual.sequence = p->sequence;
    memcpy(c->manual.requested, p->axis, sizeof(p->axis));
    c->manual_command_active = true;
    c->manual_received_ms = received_ms;
    c->manual_valid_for_ms = p->valid_for_ms;
    return APP_MOTOR_CONTROL_OK;
}

void app_motor_control_core_manual_refresh(app_motor_control_core_t *c, uint32_t now_ms)
{
    c->manual.mode = c->manual.enabled && c->manual.source==APP_MOTOR_CONTROL_SOURCE_AUTOMATIC ?
        APP_MOTOR_CONTROL_MODE_AUTOMATIC : c->manual.enabled ? APP_MOTOR_CONTROL_MODE_MANUAL :
        c->bench.enabled ? APP_MOTOR_CONTROL_MODE_BENCH : APP_MOTOR_CONTROL_MODE_OFF;
    c->manual.fault = c->bench.fault;
    c->manual.simulated = c->bench.simulated;
    c->manual.age_ms = c->manual_command_active ? (uint16_t)(now_ms-c->manual_received_ms) : 0;
    c->manual.moving = false;
    for (unsigned i = 0; i < 3; ++i)
        c->manual.moving |= c->manual.enabled && (c->manual.applied_motor[i].input_a_permille ||
            c->manual.applied_motor[i].input_b_permille);
}
