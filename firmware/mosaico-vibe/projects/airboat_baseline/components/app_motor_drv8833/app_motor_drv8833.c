// SPDX-License-Identifier: Apache-2.0
#include "app_motor_drv8833.h"
#include "drv8833_hal.h"

#include <stdlib.h>

struct app_motor_drv8833 {
    drv8833_hal_t hal;
    bool claimed;
    bool active;
    bool fault;
};

app_motor_drv8833_result_t drv8833_create_with_hal(const drv8833_hal_t *hal,
    app_motor_drv8833_handle_t *out)
{
    if (!out) return APP_MOTOR_DRV8833_INVALID_ARGUMENT;
    *out = NULL;
    if (!hal || !hal->open || !hal->write || !hal->stop)
        return APP_MOTOR_DRV8833_INVALID_ARGUMENT;
    struct app_motor_drv8833 *s = calloc(1, sizeof(*s));
    if (!s) return APP_MOTOR_DRV8833_NO_MEMORY;
    s->hal = *hal;
    *out = s;
    return APP_MOTOR_DRV8833_OK;
}

app_motor_drv8833_result_t app_motor_drv8833_create(app_motor_drv8833_handle_t *out)
{
    if (!out) return APP_MOTOR_DRV8833_INVALID_ARGUMENT;
    *out = NULL;
    drv8833_hal_t hal = {0};
    if (!drv8833_platform_create(&hal)) return APP_MOTOR_DRV8833_NO_MEMORY;
    const app_motor_drv8833_result_t result = drv8833_create_with_hal(&hal, out);
    if (result != APP_MOTOR_DRV8833_OK && hal.destroy) hal.destroy(hal.context);
    return result;
}

static app_motor_drv8833_result_t fail(struct app_motor_drv8833 *s,
    app_motor_drv8833_result_t reason)
{
    s->fault = true;
    s->active = false;
    /* stop() also handles partially initialized channels; always try both. */
    if (s->claimed) (void)s->hal.stop(s->hal.context);
    return reason;
}

app_motor_drv8833_result_t app_motor_drv8833_start(app_motor_drv8833_handle_t s)
{
    if (!s) return APP_MOTOR_DRV8833_INVALID_ARGUMENT;
    if (s->fault) return APP_MOTOR_DRV8833_INVALID_STATE;
    if (s->active) return APP_MOTOR_DRV8833_OK;
    s->claimed = true;
    if (!s->hal.open(s->hal.context) || !s->hal.stop(s->hal.context))
        return fail(s, APP_MOTOR_DRV8833_IO_ERROR);
    s->active = true;
    return APP_MOTOR_DRV8833_OK;
}

static bool valid_plan(const app_motor_output_gate_plan_t *p)
{
    if (!p) return false;
    for (unsigned i = 0; i < APP_MOTOR_SAFETY_AXIS_COUNT; ++i) {
        const uint16_t a = p->motor[i].input_a_permille;
        const uint16_t b = p->motor[i].input_b_permille;
        if (a > APP_MOTOR_DRV8833_BENCH_MAX || b > APP_MOTOR_DRV8833_BENCH_MAX ||
            (a && b) || ((a || b) && !p->outputs_allowed)) return false;
    }
    return true;
}

app_motor_drv8833_result_t app_motor_drv8833_apply(app_motor_drv8833_handle_t s,
    const app_motor_output_gate_plan_t *plan)
{
    if (!s) return APP_MOTOR_DRV8833_INVALID_ARGUMENT;
    if (!valid_plan(plan)) return fail(s, APP_MOTOR_DRV8833_INVALID_ARGUMENT);
    if (!s->active || s->fault) return APP_MOTOR_DRV8833_INVALID_STATE;
    /* First remove power from every inactive leg, including other motors. */
    for (unsigned pass = 0; pass < 2U; ++pass) {
        for (unsigned axis = 0; axis < APP_MOTOR_SAFETY_AXIS_COUNT; ++axis) {
            const uint16_t values[2] = {plan->motor[axis].input_a_permille,
                                        plan->motor[axis].input_b_permille};
            for (unsigned leg = 0; leg < 2U; ++leg) {
                if ((values[leg] != 0U) != (pass != 0U)) continue;
                if (!s->hal.write(s->hal.context, axis * 2U + leg, values[leg]))
                    return fail(s, APP_MOTOR_DRV8833_IO_ERROR);
            }
        }
    }
    return APP_MOTOR_DRV8833_OK;
}

app_motor_drv8833_result_t app_motor_drv8833_stop(app_motor_drv8833_handle_t s)
{
    if (!s) return APP_MOTOR_DRV8833_INVALID_ARGUMENT;
    s->active = false;
    if (s->claimed && !s->hal.stop(s->hal.context)) return fail(s, APP_MOTOR_DRV8833_IO_ERROR);
    return APP_MOTOR_DRV8833_OK;
}

void app_motor_drv8833_destroy(app_motor_drv8833_handle_t *handle)
{
    if (!handle || !*handle) return;
    struct app_motor_drv8833 *s = *handle;
    (void)app_motor_drv8833_stop(s);
    if (s->hal.destroy) s->hal.destroy(s->hal.context);
    free(s);
    *handle = NULL;
}
