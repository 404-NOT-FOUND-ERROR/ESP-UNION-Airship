/*
 * SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 * SPDX-License-Identifier: Apache-2.0
 * Six-axis gradient equations adapted from AirPuff's espp/filters
 * madgwick_filter.hpp; see THIRD_PARTY.md for the fixed source and changes.
 */
#include "flight_internal.h"
#include <math.h>

float flight_clamp(float v, float limit)
{
    return fmaxf(-limit, fminf(limit, v));
}

float flight_wrap(float degrees)
{
    float wrapped = fmodf(degrees + 180.0f, 360.0f);
    if (wrapped < 0.0f) wrapped += 360.0f;
    return wrapped - 180.0f;
}

bool flight_config_valid(const app_flight_config_t *c)
{
    if (!c || !isfinite(c->neutral_roll_deg) || fabsf(c->neutral_roll_deg)>90.0f ||
        !isfinite(c->neutral_pitch_deg) || fabsf(c->neutral_pitch_deg)>75.0f ||
        !isfinite(c->beta) || c->beta < 0.0f || c->beta > 1.0f ||
        !isfinite(c->gravity_min_g) || !isfinite(c->gravity_max_g) ||
        c->gravity_min_g < 0.1f || c->gravity_max_g > 4.0f ||
        c->gravity_min_g >= c->gravity_max_g || !c->stale_us ||
        c->stale_us > APP_IMU_STALE_MS * 1000U || !c->max_gap_us ||
        c->max_gap_us > APP_IMU_STALE_MS * 1000U ||
        !isfinite(c->heading_gain) || c->heading_gain < 0.0f || c->heading_gain > 10.0f ||
        !isfinite(c->rate_gain) || c->rate_gain < 0.0f || c->rate_gain > 100.0f ||
        !isfinite(c->max_rate_dps) || c->max_rate_dps <= 0.0f || c->max_rate_dps > 180.0f ||
        !isfinite(c->max_output_permille) || c->max_output_permille < 0.0f || c->max_output_permille > APP_FLIGHT_OUTPUT_MAX ||
        !isfinite(c->max_tilt_deg) || c->max_tilt_deg <= 0.0f || c->max_tilt_deg > 75.0f)
        return false;
    for (unsigned i = 0; i < 3; ++i) {
        if (!isfinite(c->gyro_bias_dps[i]) || fabsf(c->gyro_bias_dps[i]) > 50.0f) return false;
        for (unsigned j = 0; j < 3; ++j) {
            float dot = 0.0f;
            for (unsigned k = 0; k < 3; ++k) {
                if (!isfinite(c->sensor_to_body[i][k])) return false;
                dot += c->sensor_to_body[i][k] * c->sensor_to_body[j][k];
            }
            if (!isfinite(dot) || fabsf(dot - (i == j ? 1.0f : 0.0f)) > 0.001f) return false;
        }
    }
    const float (*r)[3] = c->sensor_to_body;
    const float det = r[0][0]*(r[1][1]*r[2][2]-r[1][2]*r[2][1]) -
                      r[0][1]*(r[1][0]*r[2][2]-r[1][2]*r[2][0]) +
                      r[0][2]*(r[1][0]*r[2][1]-r[1][1]*r[2][0]);
    return isfinite(det) && fabsf(det - 1.0f) <= 0.001f;
}

void flight_map(const app_flight_config_t *c, const app_imu_snapshot_t *input,
                float accel[3], float gyro[3])
{
    for (unsigned i = 0; i < 3; ++i) {
        accel[i] = gyro[i] = 0.0f;
        for (unsigned j = 0; j < 3; ++j) {
            accel[i] += c->sensor_to_body[i][j] * input->accel_g[j];
            gyro[i] += c->sensor_to_body[i][j] * (input->gyro_dps[j] - c->gyro_bias_dps[j]);
        }
    }
}

bool flight_anchor(app_flight_snapshot_t *s)
{
    /* Accelerometer measures specific force. Its negative points down. */
    const float dx = -s->accel_body_g[0], dy = -s->accel_body_g[1], dz = -s->accel_body_g[2];
    const float roll = atan2f(dy, dz), pitch = atan2f(-dx, hypotf(dy, dz));
    const float cr = cosf(roll * 0.5f), sr = sinf(roll * 0.5f);
    const float cp = cosf(pitch * 0.5f), sp = sinf(pitch * 0.5f);
    s->quaternion[0] = cr * cp;
    s->quaternion[1] = sr * cp;
    s->quaternion[2] = cr * sp;
    s->quaternion[3] = -sr * sp;
    return isfinite(roll) && isfinite(pitch);
}

bool flight_integrate(app_flight_snapshot_t *s, float beta)
{
    float *q = s->quaternion;
    const float w=q[0], x=q[1], y=q[2], z=q[3];
    const float gx=s->gyro_body_dps[0]*FLIGHT_DEG_RAD;
    const float gy=s->gyro_body_dps[1]*FLIGHT_DEG_RAD;
    const float gz=s->gyro_body_dps[2]*FLIGHT_DEG_RAD;
    float dw=0.5f*(-x*gx-y*gy-z*gz), dx=0.5f*(w*gx+y*gz-z*gy);
    float dy=0.5f*(w*gy-x*gz+z*gx), dz=0.5f*(w*gz+x*gy-y*gx);
    if (s->gravity_used && beta > 0.0f) {
        const float n=hypotf(hypotf(s->accel_body_g[0],s->accel_body_g[1]),s->accel_body_g[2]);
        const float ax=-s->accel_body_g[0]/n, ay=-s->accel_body_g[1]/n, az=-s->accel_body_g[2]/n;
        float sw=4*w*y*y+2*y*ax+4*w*x*x-2*x*ay;
        float sx=4*x*z*z-2*z*ax+4*w*w*x-2*w*ay-4*x+8*x*x*x+8*x*y*y+4*x*az;
        float sy=4*w*w*y+2*w*ax+4*y*z*z-2*z*ay-4*y+8*y*x*x+8*y*y*y+4*y*az;
        float sz=4*x*x*z-2*x*ax+4*y*y*z-2*y*ay;
        const float gradient=hypotf(hypotf(sw,sx),hypotf(sy,sz));
        /* At exact equilibrium the gradient is zero, not a usable divisor. */
        if (gradient > 1e-6f) {
            const float gain=beta/gradient;
            dw-=gain*sw; dx-=gain*sx; dy-=gain*sy; dz-=gain*sz;
        }
    }
    q[0]+=dw*s->dt_s; q[1]+=dx*s->dt_s; q[2]+=dy*s->dt_s; q[3]+=dz*s->dt_s;
    const float norm=hypotf(hypotf(q[0],q[1]),hypotf(q[2],q[3]));
    if (!isfinite(norm) || norm < 1e-6f) return false;
    for (unsigned i=0;i<4;++i) q[i]/=norm;
    return true;
}

void flight_angles(app_flight_snapshot_t *s)
{
    const float w=s->quaternion[0], x=s->quaternion[1], y=s->quaternion[2], z=s->quaternion[3];
    const float roll=atan2f(2*(w*x+y*z),1-2*(x*x+y*y));
    const float pitch=asinf(flight_clamp(2*(w*y-z*x),1.0f));
    s->roll_deg=roll*FLIGHT_RAD_DEG;
    s->pitch_deg=pitch*FLIGHT_RAD_DEG;
    s->yaw_deg=flight_wrap(atan2f(2*(w*z+x*y),1-2*(y*y+z*z))*FLIGHT_RAD_DEG);
    s->heading_valid=fabsf(cosf(pitch)) >= 0.17f;
    s->yaw_rate_dps=s->heading_valid ?
        (s->gyro_body_dps[1]*sinf(roll)+s->gyro_body_dps[2]*cosf(roll))/cosf(pitch) : 0.0f;
}
