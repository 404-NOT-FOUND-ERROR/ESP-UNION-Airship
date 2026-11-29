// SPDX-License-Identifier: Apache-2.0
#include "app_peripherals.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <windows.h>
struct app_peripherals {
    app_peripherals_snapshot_t value;
    uint64_t started_us, servo_ends_us;
    app_motor_control_handle_t motor;
};
void app_peripherals_bind_motor(app_peripherals_handle_t s,app_motor_control_handle_t motor)
{ if (s) s->motor=motor; }
bool app_peripherals_request_head(app_peripherals_handle_t s,int degrees)
{
    if (!s || degrees < -15 || degrees > 15 || !s->value.active ||
        s->value.pca!=APP_PERIPHERAL_READY || (!s->value.pca_outputs_off && s->value.servo!=APP_SERVO_HOLDING) ||
        s->value.servo==APP_SERVO_RUNNING) return false;
    s->value.head_manual=true;s->value.head_pending=false;
    s->value.head_follow=s->value.head_settled=false;
    s->value.head_target_deg=(int16_t)degrees;
    s->value.servo=APP_SERVO_RUNNING;s->value.pca_outputs_off=false;
    s->servo_ends_us=GetTickCount64()*1000ULL+1500000U;
    if (s->motor) (void)app_motor_control_post(s->motor,APP_MOTOR_CONTROL_ACTION_DISARM);
    return true;
}
bool app_peripherals_request_follow_head(app_peripherals_handle_t s,int degrees)
{
    if(!app_peripherals_request_head(s,degrees))return false;
    s->value.head_follow=true;return true;
}
void app_peripherals_cancel_head(app_peripherals_handle_t s)
{
    if (!s) return;
    s->value.head_pending=false;s->value.head_follow=s->value.head_settled=false;
    if (s->value.servo==APP_SERVO_RUNNING || s->value.servo==APP_SERVO_HOLDING) {
        s->value.servo=APP_SERVO_IDLE;
        s->value.pca_outputs_off=true;
    }
}
esp_err_t app_peripherals_start(app_peripherals_handle_t *out)
{
    if (!out) return ESP_ERR_INVALID_ARG;
    *out = calloc(1, sizeof(**out));
    return *out ? ESP_OK : ESP_ERR_NO_MEM;
}
void app_peripherals_request(app_peripherals_handle_t s, bool start)
{
    if (!s) return;
    if (s->value.active==start) return;
    if (start) {
        s->value = (app_peripherals_snapshot_t) {.active = true, .simulated = true};
        s->started_us = GetTickCount64() * 1000ULL;
    } else {
        s->value.active = false; s->value.valid = false; s->value.body_imu.valid = false;
        s->value.head_follow=s->value.head_settled=false;
        if (s->value.servo == APP_SERVO_RUNNING || s->value.servo == APP_SERVO_HOLDING) {
            s->value.servo = APP_SERVO_IDLE;
            s->value.pca_outputs_off = true;
        }
    }
}
bool app_peripherals_request_servo_test(app_peripherals_handle_t s)
{
    if (!s || !s->value.active || s->value.pca != APP_PERIPHERAL_READY ||
        !s->value.pca_outputs_off) return false;
    s->value.servo = APP_SERVO_RUNNING;
    s->value.pca_outputs_off = false;
    s->servo_ends_us = GetTickCount64() * 1000ULL + 2200000ULL;
    return true;
}
esp_err_t app_peripherals_read(app_peripherals_handle_t s, app_peripherals_snapshot_t *out)
{
    if (!s || !out) return ESP_ERR_INVALID_ARG;
    uint64_t now = GetTickCount64() * 1000ULL;
    if (s->value.active && now - s->started_us >= 100000ULL) {
        char mode[24] = "ready";
        float height_cm=0,vertical_speed=0;
        const char *file = getenv("AIRBOAT_PERIPHERAL_FIXTURE");
        FILE *f = file ? fopen(file, "r") : NULL;
        if (f) { (void)fscanf(f,"%23s %f %f",mode,&height_cm,&vertical_speed); fclose(f); }
        bool missing = strncmp(mode, "missing", 7) == 0;
        bool fault = strncmp(mode, "fault", 5) == 0;
        bool wrong = strncmp(mode, "wrong", 5) == 0;
        const bool height_missing=strncmp(mode,"height-missing",14)==0;
        bool body_missing = missing || strncmp(mode, "body-missing", 12) == 0;
        s->value.pca = missing ? APP_PERIPHERAL_MISSING : fault ? APP_PERIPHERAL_ERROR : APP_PERIPHERAL_READY;
        s->value.bmp = missing ? APP_PERIPHERAL_MISSING : fault ? APP_PERIPHERAL_ERROR :
            wrong ? APP_PERIPHERAL_WRONG_ID : APP_PERIPHERAL_READY;
        if (s->value.servo == APP_SERVO_RUNNING) {
            if (missing || fault) s->value.servo = APP_SERVO_FAILED;
            else if (now >= s->servo_ends_us) {
                s->value.servo = s->value.head_follow?APP_SERVO_HOLDING:APP_SERVO_COMPLETE;
                s->value.head_settled=s->value.head_follow;
                if (!s->value.head_target_deg) s->value.head_manual=false;
            }
        }
        s->value.pca_outputs_off = !missing && !fault &&
            s->value.servo != APP_SERVO_RUNNING && s->value.servo != APP_SERVO_FAILED && s->value.servo!=APP_SERVO_HOLDING;
        s->value.valid = !missing && !fault && !wrong;
        s->value.bmp_address = missing ? 0 : 0x47; s->value.bmp_chip_id = wrong ? 0x51 : 0x50;
        s->value.pca_error = fault ? ESP_ERR_TIMEOUT : 0;
        s->value.bmp_error = fault ? ESP_ERR_TIMEOUT : 0;
        app_body_imu_diagnostic_t *body = &s->value.body_imu;
        body->state = body_missing ? APP_PERIPHERAL_MISSING : fault ? APP_PERIPHERAL_ERROR :
            wrong ? APP_PERIPHERAL_WRONG_ID : APP_PERIPHERAL_READY;
        body->address = body_missing ? 0 : 0x69;
        body->chip_id = wrong ? 0x23 : body_missing || fault ? 0 : 0x24;
        body->valid = body->state == APP_PERIPHERAL_READY;
        body->error = fault ? ESP_ERR_TIMEOUT : 0;
        if (s->value.valid && now - s->value.sampled_us >= 100000ULL) {
            s->value.sampled_us = now; ++s->value.samples;
            s->value.pressure_pa = 101325.0f + (float)(s->value.samples % 10);
            s->value.temperature_c = 24.5f;
            s->value.altitude_valid=!height_missing;
            s->value.altitude_cm=height_cm;
            s->value.vertical_speed_cm_s=vertical_speed;
        }
        if (body->valid && now - body->sampled_us >= 500000ULL) {
            body->sampled_us = now;
            ++body->samples;
            body->accel_g[0] = (float)(body->samples % 10) / 20.0f;
            body->accel_g[2] = 0.98f;
            body->gyro_dps[1] = -1.3f;
        }
    }
    *out = s->value;
    return ESP_OK;
}
