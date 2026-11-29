// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "app_motor_safety.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct app_motor_control *app_motor_control_handle_t;

typedef enum {
    APP_MOTOR_CONTROL_ACTION_ARM = 0,
    APP_MOTOR_CONTROL_ACTION_DISARM,
    APP_MOTOR_CONTROL_ACTION_ESTOP,
    APP_MOTOR_CONTROL_ACTION_CLEAR_ESTOP,
    APP_MOTOR_CONTROL_ACTION_BENCH_PREPARE,
    APP_MOTOR_CONTROL_ACTION_BENCH_M1,
    APP_MOTOR_CONTROL_ACTION_BENCH_M2,
    APP_MOTOR_CONTROL_ACTION_BENCH_M3,
    APP_MOTOR_CONTROL_ACTION_BENCH_ALL,
    APP_MOTOR_CONTROL_ACTION_MANUAL_PREPARE,
    APP_MOTOR_CONTROL_ACTION_MANUAL_RELEASE,
    APP_MOTOR_CONTROL_ACTION_REMOTE_PREPARE,
    APP_MOTOR_CONTROL_ACTION_REMOTE_RELEASE,
} app_motor_control_action_t;

typedef enum {
    APP_MOTOR_CONTROL_OK = 0,
    APP_MOTOR_CONTROL_INVALID_ARGUMENT,
    APP_MOTOR_CONTROL_NO_MEMORY,
    APP_MOTOR_CONTROL_QUEUE_FULL,
    APP_MOTOR_CONTROL_INVALID_STATE,
    APP_MOTOR_CONTROL_TIMEOUT,
} app_motor_control_result_t;

#define APP_MOTOR_CONTROL_BENCH_PULSE_MS 200U
#define APP_MOTOR_CONTROL_BENCH_ALL ((uint8_t)APP_MOTOR_SAFETY_AXIS_COUNT)
#define APP_MOTOR_CONTROL_MANUAL_REFRESH_MS 50U
#define APP_MOTOR_CONTROL_MANUAL_MAX APP_MOTOR_SAFETY_DUTY_MAX
#define APP_MOTOR_CONTROL_DUTY_STEP 100U

typedef enum {
    APP_MOTOR_CONTROL_MODE_OFF = 0,
    APP_MOTOR_CONTROL_MODE_BENCH,
    APP_MOTOR_CONTROL_MODE_MANUAL,
    APP_MOTOR_CONTROL_MODE_AUTOMATIC,
} app_motor_control_mode_t;

typedef enum {
    APP_MOTOR_CONTROL_SOURCE_NONE = 0,
    APP_MOTOR_CONTROL_SOURCE_TOUCH,
    APP_MOTOR_CONTROL_SOURCE_PHONE,
    APP_MOTOR_CONTROL_SOURCE_AUTOMATIC,
} app_motor_control_source_t;

typedef struct {
    int16_t axis[APP_MOTOR_SAFETY_AXIS_COUNT]; /**< Complete input, -1000..1000 permille. */
    app_motor_control_source_t source;
    uint32_t epoch; /**< Acquire from read_manual() after prepare/release; boot-lifetime token. */
    uint32_t sequence; /**< Nonzero, increasing within epoch; wrap uses half-range ordering. */
    uint16_t valid_for_ms; /**< 1..250ms from owner-clock reception; no separate keepalive. */
} app_motor_control_manual_command_t;

typedef struct {
    int16_t mix[3][3]; /**< Output row/input column, -1000..1000; summed then clamped. */
    uint16_t minimum[3]; /**< Nonzero starting duty, 0..limit; zero input stays zero. */
    uint16_t limit[3]; /**< 0..1000 permille per physical motor. */
} app_motor_control_mapping_t;

typedef struct {
    app_motor_control_mode_t mode;
    app_motor_control_source_t source;
    bool enabled, moving, fault, simulated, timed_out;
    uint32_t epoch, sequence, rejected_requests;
    uint16_t age_ms;
    int16_t requested[3];
    app_motor_safety_motor_output_t applied_motor[3]; /**< Last successful HAL plan. */
    app_motor_control_mapping_t mapping;
} app_motor_control_manual_snapshot_t;

typedef struct {
    bool enabled;
    bool pulse_active;
    bool fault; /**< Software-detected adapter failure; cleared by reboot. */
    bool simulated;
    uint8_t selected_axis; /**< M1=0, M2=1, M3=2, ALL=3; selection always disarms. */
    int16_t pulse_permille; /**< Signed 100..1000 in steps of 100; zero while idle. */
    uint16_t remaining_ms;
    uint32_t completed_pulses;
    uint32_t rejected_requests;
    app_motor_safety_motor_output_t applied; /**< Last successful HAL plan, not electrical feedback. */
    app_motor_safety_motor_output_t applied_motor[APP_MOTOR_SAFETY_AXIS_COUNT];
} app_motor_control_bench_snapshot_t;

/** Start one boot-lifetime owner task with inhibited outputs. */
app_motor_control_result_t app_motor_control_create(app_motor_control_handle_t *out_handle);

/** Queue a UI safety action; E-STOP and DISARM replace pending lower-priority actions. */
app_motor_control_result_t app_motor_control_post(
    app_motor_control_handle_t handle, app_motor_control_action_t action);

/** Queue a bounded motion command with its owner-clock receipt time. */
app_motor_control_result_t app_motor_control_submit(
    app_motor_control_handle_t handle, const app_motor_safety_command_t *command);

/** Queue one fixed 200ms pulse (signed 100..1000, step 100). Requires BENCH_PREPARE. */
app_motor_control_result_t app_motor_control_bench_pulse(
    app_motor_control_handle_t handle, int16_t signed_permille);

/** Queue a pulse for this exact selection; stale cross-axis requests are rejected. */
app_motor_control_result_t app_motor_control_bench_pulse_axis(
    app_motor_control_handle_t handle, uint8_t axis, int16_t signed_permille);

/** Copy adapter/session state. Same thread-safety contract as read(). */
app_motor_control_result_t app_motor_control_read_bench(
    app_motor_control_handle_t handle, app_motor_control_bench_snapshot_t *out_snapshot);

/** Latest-value mailbox. Success means queued; the owner validates token/age/order. */
app_motor_control_result_t app_motor_control_manual_submit(
    app_motor_control_handle_t handle, const app_motor_control_manual_command_t *command);

/** Priority change: stops both modes and requires preparation; copied, RAM-only. */
app_motor_control_result_t app_motor_control_manual_configure(
    app_motor_control_handle_t handle, const app_motor_control_mapping_t *mapping);

app_motor_control_result_t app_motor_control_read_manual(
    app_motor_control_handle_t handle, app_motor_control_manual_snapshot_t *out_snapshot);

/** Copy the latest task-owned safety snapshot. */
app_motor_control_result_t app_motor_control_read(
    app_motor_control_handle_t handle, app_motor_safety_snapshot_t *out_snapshot);

/** Stop the task, force DISARMED and release the handle. */
app_motor_control_result_t app_motor_control_destroy(app_motor_control_handle_t *handle);

#ifdef __cplusplus
}
#endif
