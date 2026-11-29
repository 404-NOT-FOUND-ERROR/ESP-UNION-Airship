// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "app_motor_control.h"

typedef struct app_peripherals *app_peripherals_handle_t;
typedef enum {
    APP_PERIPHERAL_UNCHECKED, APP_PERIPHERAL_READY,
    APP_PERIPHERAL_MISSING, APP_PERIPHERAL_ERROR, APP_PERIPHERAL_WRONG_ID,
} app_peripheral_state_t;
typedef enum {
    APP_SERVO_IDLE, APP_SERVO_RUNNING, APP_SERVO_COMPLETE, APP_SERVO_FAILED, APP_SERVO_HOLDING,
} app_servo_state_t;

typedef enum {
    APP_PRESSURE_FAULT_NONE, APP_PRESSURE_FAULT_TRANSFER,
    APP_PRESSURE_FAULT_NO_DATA, APP_PRESSURE_FAULT_VALUE,
} app_pressure_fault_t;
typedef struct {
    app_peripheral_state_t state;
    bool valid;
    uint8_t address, chip_id;
    int error, api_error;
    float accel_g[3], gyro_dps[3];  /* Sensor axes, before installation mapping. */
    uint64_t sampled_us;           /* Monotonic time from boot. */
    uint32_t samples;
} app_body_imu_diagnostic_t;
typedef struct {
    bool active, valid, pca_outputs_off, simulated;
    app_peripheral_state_t pca, bmp;
    app_servo_state_t servo;
    uint8_t bmp_address, bmp_chip_id, pca_mode1, pca_mode2;
    float pressure_pa, temperature_c;
    bool altitude_valid;
    float altitude_cm, vertical_speed_cm_s;
    bool head_manual, head_pending, head_follow, head_settled;
    int16_t head_target_deg; /* Relative to calibrated 1500us center; no angle feedback. */
    uint64_t sampled_us;
    uint32_t samples;
    int pca_error, bmp_error, bmp_api_error;
    app_pressure_fault_t pressure_fault;
    uint32_t pressure_failures, pressure_recoveries;
    float rejected_pressure_pa, rejected_temperature_c; /* Diagnostic only, never flight input. */
    app_body_imu_diagnostic_t body_imu;
} app_peripherals_snapshot_t;

/** Boot-lifetime optional service. Start before UI/camera owners; does no probing.
 * NULL on allocation/start failure. Shared BSP bus is borrowed, never reset/deleted. */
esp_err_t app_peripherals_start(app_peripherals_handle_t *out);
/** Nonblocking, thread-safe mailbox. Start restarts discovery; stop cancels the
 * bench sequence and invalidates samples immediately. */
void app_peripherals_request(app_peripherals_handle_t owner, bool start);
/** Queue one channel 0 bench sequence for the current detection session. */
bool app_peripherals_request_servo_test(app_peripherals_handle_t owner);
/** Bind once before UI use; motor owner outlives this boot-lifetime owner. */
void app_peripherals_bind_motor(app_peripherals_handle_t owner,app_motor_control_handle_t motor);
/** Stop propulsion before one bounded -15..15 degree head command. Zero returns
 * to center and releases the flight inhibit only after settle; no automatic head tracking. */
bool app_peripherals_request_head(app_peripherals_handle_t owner,int degrees);
/* Exclusive follow pose: stop propulsion, settle, then hold PWM at the joint.
 * Compensation/admission uses only head_follow && head_settled, never a pending command. */
bool app_peripherals_request_follow_head(app_peripherals_handle_t owner,int degrees);
/** Cancel pending/manual head PWM, keeping pressure sampling active. */
void app_peripherals_cancel_head(app_peripherals_handle_t owner);
/** Thread-safe copied snapshot, no bus access. valid also requires active + fresh data. */
esp_err_t app_peripherals_read(app_peripherals_handle_t owner, app_peripherals_snapshot_t *out);
