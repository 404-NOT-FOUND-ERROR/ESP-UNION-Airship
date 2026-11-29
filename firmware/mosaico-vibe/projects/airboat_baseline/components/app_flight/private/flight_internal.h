// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "app_flight.h"

#define FLIGHT_DEG_RAD 0.01745329251994329577f
#define FLIGHT_RAD_DEG 57.29577951308232088f
#define FLIGHT_MAX_LEASE_US 250000U

struct app_flight {
    app_flight_config_t config;
    app_flight_snapshot_t snapshot;
    app_flight_target_t target;
    app_flight_preview_state_t preview_state;
    uint64_t last_now_us, watermark_us, last_sequence, target_floor_us;
    bool continuous, target_active;
    float head_pitch_deg;
    float neutral_rotation[3][3]; /* Fixed, accepted mount -> balanced FRD. */
};

bool flight_config_valid(const app_flight_config_t *config);
void flight_map(const app_flight_config_t *config, const app_imu_snapshot_t *input,
                float accel[3], float gyro[3]);
bool flight_anchor(app_flight_snapshot_t *snapshot);
bool flight_integrate(app_flight_snapshot_t *snapshot, float beta);
void flight_angles(app_flight_snapshot_t *snapshot);
float flight_wrap(float degrees);
float flight_clamp(float value, float limit);
void flight_invalidate(struct app_flight *flight, app_flight_state_t state);
bool flight_refresh(struct app_flight *flight, uint64_t now_us);
