// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stddef.h>
#include "app_peripherals.h"
#include "bmp5.h"
#include "bmi2.h"

#define PERIPHERAL_SAMPLE_US 100000ULL
#define PERIPHERAL_FRESH_US 350000ULL
#define BODY_IMU_TRANSFER_BYTES 32U
#define BODY_IMU_FRESH_US 1000000ULL
#define BMP_BASELINE_SAMPLES 5U
typedef struct {
    void *context;
    int (*probe)(void *, uint8_t);
    int (*read)(void *, uint8_t, uint8_t, uint8_t *, size_t);
    int (*write)(void *, uint8_t, uint8_t, const uint8_t *, size_t);
    void (*delay_us)(void *, uint32_t);
    bool (*check_current)(void *);
    bool external_imu_enabled;
} peripheral_io_t;
typedef struct {
    peripheral_io_t io;
    app_peripherals_snapshot_t value;
    struct bmp5_dev sensor;
    struct bmp5_osr_odr_press_config config;
    uint64_t next_sample_us, started_us;
    uint64_t altitude_previous_us;
    float altitude_baseline_pa, altitude_filtered_cm, vertical_speed_filtered_cm_s;
    float baseline_pressure_sum_pa, baseline_pressure_min_pa, baseline_pressure_max_pa;
    unsigned baseline_stable_samples;
    unsigned pressure_retry_count;
    uint64_t servo_step_us, servo_limit_us;
    unsigned servo_step;
    bool servo_manual, servo_hold;
    int servo_target_deg;
    const char *pca_stage;
    unsigned pca_off_verified;
    struct bmi2_dev body_sensor;
    bool body_configuring, body_needs_standby;
    uint64_t body_started_us;
} peripheral_core_t;

void peripheral_core_init(peripheral_core_t *, const peripheral_io_t *);
void peripheral_core_begin(peripheral_core_t *, uint64_t now_us);
bool peripheral_core_servo_test(peripheral_core_t *, uint64_t now_us);
bool peripheral_core_head(peripheral_core_t *, int degrees,uint64_t now_us);
void peripheral_core_poll(peripheral_core_t *, uint64_t now_us);
void peripheral_core_cancel_servo(peripheral_core_t *);
void peripheral_core_stop(peripheral_core_t *);
void body_imu_begin(peripheral_core_t *);
void body_imu_poll(peripheral_core_t *, uint64_t now_us);
void body_imu_stop(peripheral_core_t *);
