// SPDX-License-Identifier: Apache-2.0
/* Host-only sensor boundary: production UI and trigger code remain shared. */
#include "app_imu.h"
#include "app_airboat_clock.h"
#include "app_airboat_response_log.h"
#include "imu_shake.h"
#include <math.h>
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct app_imu {
    uint32_t samples;
    imu_shake_t shake;
    SRWLOCK snapshot_lock;
    app_imu_snapshot_t cached;
};

/* Windows fixture replacement can briefly deny fopen. Preserve the original
 * observation timestamp, just as the board's snapshot source does; this never
 * renews a stale sample or overrides an explicit valid=0 fault fixture. */
static esp_err_t previous_snapshot(app_imu_handle_t imu,app_imu_snapshot_t *out)
{
    AcquireSRWLockShared(&imu->snapshot_lock);*out=imu->cached;
    ReleaseSRWLockShared(&imu->snapshot_lock);
    const uint64_t now=(uint64_t)app_airboat_clock_now_ms64()*1000U;
    return out->valid && out->timestamp_us<=now && now-out->timestamp_us<100000U ? ESP_OK:ESP_FAIL;
}

esp_err_t app_imu_start(app_imu_handle_t *out)
{
    if (!out || *out) return ESP_ERR_INVALID_ARG;
    *out = calloc(1, sizeof(**out));
    return *out ? ESP_OK : ESP_ERR_NO_MEM;
}

esp_err_t app_imu_read(app_imu_handle_t imu, app_imu_snapshot_t *out)
{
    if (!imu || !out) return ESP_ERR_INVALID_ARG;
    float roll = 0.0f, pitch = 0.0f, gyro = 0.0f;
    int valid = 1;
    const char *fixture = getenv("AIRBOAT_PC_POSTURE_FILE");
    float swing = 0.0f;
    float gyro_axes[3]={0};
    bool explicit_gyro=false;
    if (fixture) {
        FILE *file = fopen(fixture, "r");
        if (!file) return previous_snapshot(imu,out);
        const int fields = fscanf(file, "%f %f %d %f %f %f %f %f", &roll, &pitch, &valid, &gyro, &swing,
            &gyro_axes[0],&gyro_axes[1],&gyro_axes[2]);
        explicit_gyro=fields==8;
        fclose(file);
        if (fields < 4) return previous_snapshot(imu,out);
    }
    const float r = roll * 0.01745329252f, p = pitch * 0.01745329252f;
    memset(out, 0, sizeof(*out));
    out->valid = valid != 0;
    out->state = out->valid ? APP_IMU_RUNNING : APP_IMU_FAULTED;
    out->timestamp_us = (uint64_t)app_airboat_clock_now_ms64() * 1000U;
    out->sample_count = (uint32_t)InterlockedIncrement((volatile LONG *)&imu->samples);
    /* Convert a simulated body gravity vector back to real sensor coordinates. */
    out->accel_g[0] = -sinf(r) * cosf(p) + swing;
    out->accel_g[1] = -sinf(p);
    out->accel_g[2] = cosf(r) * cosf(p);
    out->gyro_dps[0] = -gyro;
    if(explicit_gyro)memcpy(out->gyro_dps,gyro_axes,sizeof(gyro_axes));
    AcquireSRWLockExclusive(&imu->snapshot_lock);imu->cached=*out;
    ReleaseSRWLockExclusive(&imu->snapshot_lock);
    return ESP_OK;
}

app_imu_shake_t app_imu_read_shake(app_imu_handle_t imu, bool enabled)
{
    if (!imu) return APP_IMU_SHAKE_NONE;
    app_imu_snapshot_t sample;
    return imu_shake_update(&imu->shake,
        enabled && app_imu_read(imu, &sample) == ESP_OK ? &sample : NULL);
}

esp_err_t app_imu_stop(app_imu_handle_t imu, uint32_t timeout_ms)
{
    (void)timeout_ms;
    free(imu);
    return ESP_OK;
}

void app_airboat_response_log(app_response_event_kind_t event,
    const app_response_snapshot_t *response, uint32_t now_ms)
{
    fprintf(stderr, "airboat_trigger: {\"event\":\"%s\",\"result\":%u,\"recipe\":\"%s\","
        "\"revision\":%lu,\"at_ms\":%lu,\"simulated\":true}\n",
        event == APP_RESPONSE_EVENT_TILT ? "tilt" : "idle_look",
        (unsigned)response->event_result, app_response_recipe_name(response->recipe),
        (unsigned long)response->revision, (unsigned long)now_ms);
    fflush(stderr);
}
