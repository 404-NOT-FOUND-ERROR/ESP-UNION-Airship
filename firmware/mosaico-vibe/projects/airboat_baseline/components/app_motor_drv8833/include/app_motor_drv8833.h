// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "app_motor_output_gate.h"

#ifdef __cplusplus
extern "C" {
#endif

#define APP_MOTOR_DRV8833_GPIO_A 46
#define APP_MOTOR_DRV8833_GPIO_B 47
#define APP_MOTOR_DRV8833_M2_GPIO_A 11
#define APP_MOTOR_DRV8833_M2_GPIO_B 10
#define APP_MOTOR_DRV8833_M3_GPIO_A 38
#define APP_MOTOR_DRV8833_M3_GPIO_B 5
#define APP_MOTOR_DRV8833_INPUT_COUNT (APP_MOTOR_SAFETY_AXIS_COUNT * 2U)
#define APP_MOTOR_DRV8833_PWM_HZ 10000U
#define APP_MOTOR_DRV8833_BENCH_MAX APP_MOTOR_SAFETY_DUTY_MAX

typedef struct app_motor_drv8833 *app_motor_drv8833_handle_t;
typedef enum {
    APP_MOTOR_DRV8833_OK = 0,
    APP_MOTOR_DRV8833_INVALID_ARGUMENT,
    APP_MOTOR_DRV8833_NO_MEMORY,
    APP_MOTOR_DRV8833_INVALID_STATE,
    APP_MOTOR_DRV8833_IO_ERROR,
} app_motor_drv8833_result_t;

/** Allocate an inert adapter. GPIO ownership starts only at start(). */
app_motor_drv8833_result_t app_motor_drv8833_create(app_motor_drv8833_handle_t *out);
/** Claim the six H1 inputs and initialize them low. Faults require reboot. */
app_motor_drv8833_result_t app_motor_drv8833_start(app_motor_drv8833_handle_t handle);
/** Apply one gated axis at a time; zero every inactive input before energizing. */
app_motor_drv8833_result_t app_motor_drv8833_apply(app_motor_drv8833_handle_t handle,
    const app_motor_output_gate_plan_t *plan);
/** Hold claimed inputs low; leave the shared 3.3V supply enabled. */
app_motor_drv8833_result_t app_motor_drv8833_stop(app_motor_drv8833_handle_t handle);
/** Stop before releasing memory. Single owner; no concurrent calls. */
void app_motor_drv8833_destroy(app_motor_drv8833_handle_t *handle);

#ifdef __cplusplus
}
#endif
