// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "app_imu_types.h"

typedef struct {
    uint32_t first_ms, last_ms;
    int8_t sign;
    uint8_t lobes;
} imu_shake_axis_t;

typedef struct {
    imu_shake_axis_t axis[6];
    float gravity[3];
    uint64_t last_us;
    uint32_t quiet_ms, shake_ms;
    bool seen, quiet, armed, triggered;
    app_imu_shake_t phase;
} imu_shake_t;

/** Only the sampling owner calls this. NULL/invalid samples reset continuity. */
app_imu_shake_t imu_shake_update(imu_shake_t *s, const app_imu_snapshot_t *sample);
