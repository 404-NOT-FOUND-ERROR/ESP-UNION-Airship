// SPDX-License-Identifier: Apache-2.0
#include "imu_shake.h"
#include <math.h>
#include <string.h>

#define MAX_GAP_US 120000U
#define WINDOW_MS 1250U
#define MIN_REVERSAL_MS 85U
#define MIN_LOBES 4U
#define ARM_QUIET_MS 500U
#define SETTLE_MS 750U
#define COOLDOWN_MS 20000U
#define GRAVITY_FILTER_US 300000.0f
#define ACCEL_STRONG_G 0.20f
#define ACCEL_QUIET_G 0.09f
#define GYRO_STRONG_DPS 65.0f
#define GYRO_QUIET_DPS 20.0f

static void clear_stream(imu_shake_t *s)
{
    s->seen = s->quiet = s->armed = false;
    s->phase = APP_IMU_SHAKE_NONE;
    memset(s->axis, 0, sizeof(s->axis));
}

static bool alternates(imu_shake_axis_t *a, float value, float threshold, uint32_t now)
{
    if (a->lobes && now - a->first_ms > WINDOW_MS) a->lobes = 0U;
    if (fabsf(value) < threshold) return false;
    const int8_t sign = value > 0.0f ? 1 : -1;
    if (!a->lobes) {
        *a = (imu_shake_axis_t){now, now, sign, 1U};
    } else if (sign != a->sign && now - a->last_ms >= MIN_REVERSAL_MS) {
        a->last_ms = now;
        a->sign = sign;
        ++a->lobes;
    }
    return a->lobes >= MIN_LOBES;
}

app_imu_shake_t imu_shake_update(imu_shake_t *s, const app_imu_snapshot_t *sample)
{
    if (!sample || !sample->valid) {
        clear_stream(s);
        return s->phase;
    }
    for (unsigned i = 0; i < 3U; ++i) {
        if (!isfinite(sample->accel_g[i]) || !isfinite(sample->gyro_dps[i])) {
            clear_stream(s);
            return s->phase;
        }
    }
    const uint64_t stamp = sample->timestamp_us;
    if (s->seen && stamp == s->last_us) return s->phase;
    const uint64_t gap = stamp - s->last_us;
    if (s->seen && gap > MAX_GAP_US) clear_stream(s);
    s->last_us = stamp;
    if (!s->seen) {
        s->seen = true;
        memcpy(s->gravity, sample->accel_g, sizeof(s->gravity));
        return s->phase;
    }
    const uint32_t now = (uint32_t)(stamp / 1000U);
    const float alpha = (float)gap / (GRAVITY_FILTER_US + (float)gap);
    float dyn[3];
    float accel2 = 0.0f, gyro2 = 0.0f;
    for (unsigned i = 0; i < 3U; ++i) {
        dyn[i] = sample->accel_g[i] - s->gravity[i];
        s->gravity[i] += alpha * dyn[i];
        accel2 += dyn[i] * dyn[i];
        gyro2 += sample->gyro_dps[i] * sample->gyro_dps[i];
    }
    if (accel2 < ACCEL_QUIET_G * ACCEL_QUIET_G && gyro2 < GYRO_QUIET_DPS * GYRO_QUIET_DPS) {
        if (!s->quiet) s->quiet_ms = now;
        s->quiet = true;
        if (s->phase == APP_IMU_SHAKE_MOVING && now - s->quiet_ms >= SETTLE_MS)
            s->phase = APP_IMU_SHAKE_SETTLED;
        if (!s->armed && s->phase != APP_IMU_SHAKE_MOVING && now - s->quiet_ms >= ARM_QUIET_MS &&
            (!s->triggered || now - s->shake_ms >= COOLDOWN_MS)) {
            s->armed = true;
            s->phase = APP_IMU_SHAKE_NONE;
            memset(s->axis, 0, sizeof(s->axis));
        }
    } else {
        s->quiet = false;
    }
    if (s->armed) {
        bool detected = false;
        for (unsigned i = 0; i < 3U; ++i) {
            detected |= alternates(&s->axis[i], dyn[i], ACCEL_STRONG_G, now);
            detected |= alternates(&s->axis[3U + i], sample->gyro_dps[i], GYRO_STRONG_DPS, now);
        }
        if (detected) {
            s->phase = APP_IMU_SHAKE_MOVING;
            s->armed = false;
            s->triggered = true;
            s->shake_ms = now;
        }
    }
    return s->phase;
}
