// SPDX-License-Identifier: Apache-2.0
#include "ui_peripherals.h"
#include "bundle_gsp.h"
#include <stdio.h>

void ui_peripherals_init(ui_peripherals_t *v, esp_gsp_handle_t ui, app_peripherals_handle_t owner)
{
    *v = (ui_peripherals_t) {.ui = ui, .owner = owner, .dirty = true};
}
void ui_peripherals_open(ui_peripherals_t *v, bool open)
{
    if (v->open == open) return;
    v->open = open; v->dirty = true;
    /* Page visibility does not stop the flight's shared pressure source. */
    if (open) app_peripherals_request(v->owner,true);
}
void ui_peripherals_toggle(ui_peripherals_t *v)
{
    if (!v->open) return;
    (void)app_peripherals_read(v->owner, &v->snapshot);
    app_peripherals_request(v->owner, !v->snapshot.active);
    v->dirty = true;
}
void ui_peripherals_servo_test(ui_peripherals_t *v)
{
    if (v->open && app_peripherals_request_servo_test(v->owner)) v->dirty = true;
}
static const char *status(app_peripheral_state_t state, int error, bool active)
{
    if (state == APP_PERIPHERAL_UNCHECKED) return active ? "检测中" : "已停止";
    switch (state) {
    case APP_PERIPHERAL_READY: return "已连接";
    case APP_PERIPHERAL_MISSING: return "未检测到";
    case APP_PERIPHERAL_WRONG_ID: return "芯片不匹配";
    case APP_PERIPHERAL_ERROR: return error == ESP_ERR_TIMEOUT ? "总线超时" : "读取失败";
    default: return "";
    }
}
esp_gsp_err_t ui_peripherals_tick(ui_peripherals_t *v, uint32_t now_ms)
{
    app_peripherals_snapshot_t *s = &v->snapshot;
    const app_servo_state_t old_servo = s->servo;
    const app_peripheral_state_t old_pca = s->pca;
    const bool old_off = s->pca_outputs_off, old_active = s->active;
    (void)app_peripherals_read(v->owner, s);
    if (s->servo != old_servo || s->pca != old_pca ||
        s->pca_outputs_off != old_off || s->active != old_active) v->dirty = true;
    if (!v->open || (!v->dirty && now_ms - v->shown_ms < 500)) return ESP_GSP_OK;
    char line[96];
    esp_gsp_err_t error;
#define SHOW(field, text) do { error = gsp_airboat_##field##_set_text(v->ui, text); if (error != ESP_GSP_OK) return error; } while (0)
    if (!v->owner) snprintf(line, sizeof(line), "服务未启动");
    else if (s->servo == APP_SERVO_RUNNING) snprintf(line, sizeof(line), "0x40 · 舵机点动中");
    else if (s->servo == APP_SERVO_COMPLETE) snprintf(line, sizeof(line), "0x40 · 点动完成 · 输出关闭");
    else if (s->servo == APP_SERVO_FAILED) snprintf(line, sizeof(line), "0x40 · 点动失败 · %s",
        s->pca_outputs_off ? "输出关闭" : "关闭未确认");
    else if (!s->active) snprintf(line, sizeof(line), "0x40 · 已停止");
    else snprintf(line, sizeof(line), "0x40 · %s%s", status(s->pca, s->pca_error, s->active),
        s->pca_outputs_off ? " · 输出关闭" : "");
    SHOW(periph_pca, line);
    const char *pressure_status=s->pressure_fault==APP_PRESSURE_FAULT_NO_DATA ? "采样超时" :
        status(s->bmp,s->bmp_error,s->active);
    if (s->bmp_address) snprintf(line, sizeof(line), "0x%02X / ID %02X · %s", s->bmp_address,
        s->bmp_chip_id, pressure_status);
    else snprintf(line, sizeof(line), "%s", status(s->bmp, s->bmp_error, s->active));
    SHOW(periph_bmp, line);
    if (s->valid) snprintf(line, sizeof(line), "%.2f hPa", (double)s->pressure_pa / 100.0);
    else snprintf(line, sizeof(line), "-- hPa");
    SHOW(periph_pressure, line);
    if (s->valid) snprintf(line, sizeof(line), "%.2f C", (double)s->temperature_c);
    else snprintf(line, sizeof(line), "-- C");
    SHOW(periph_temperature, line);
    if (s->sampled_us) snprintf(line, sizeof(line), "%s%lu · %s", s->simulated ? "模拟 " : "采样 ",
        (unsigned long)s->samples, s->active ? "10 Hz" : "已停止");
    else snprintf(line, sizeof(line), "%s", s->simulated ? "模拟数据" : "等待读数");
    SHOW(periph_sample, line);
    const app_body_imu_diagnostic_t *body = &s->body_imu;
    const char *body_status = !s->active ? "已停止" :
        body->state == APP_PERIPHERAL_READY && !body->valid ? "等待读数" :
        status(body->state, body->error, s->active);
    if (body->state==APP_PERIPHERAL_MISSING) snprintf(line,sizeof(line),"外置 BMI270 · 未启用");
    else if (body->address && s->active) snprintf(line, sizeof(line), "外置 BMI270 · %s · %02X/%02X",
        body_status, body->address, body->chip_id);
    else snprintf(line, sizeof(line), "艇身 BMI270 · %s", body_status);
    SHOW(periph_body, line);
    if (body->valid) snprintf(line, sizeof(line), "X %+.2f  Y %+.2f  Z %+.2f g",
        body->accel_g[0], body->accel_g[1], body->accel_g[2]);
    else snprintf(line, sizeof(line), "X --  Y --  Z -- g");
    SHOW(periph_body_accel, line);
    if (body->valid) snprintf(line, sizeof(line), "X %+.1f  Y %+.1f  Z %+.1f deg/s",
        body->gyro_dps[0], body->gyro_dps[1], body->gyro_dps[2]);
    else snprintf(line, sizeof(line), "X --  Y --  Z -- deg/s");
    SHOW(periph_body_gyro, line);
    SHOW(periph_toggle, s->active ? "停止检测" : "重新检测");
    error = gsp_airboat_periph_servo_set_visible(v->ui, s->active &&
        s->pca == APP_PERIPHERAL_READY && s->servo != APP_SERVO_RUNNING && s->pca_outputs_off);
    if (error != ESP_GSP_OK) return error;
#undef SHOW
    v->dirty = false; v->shown_ms = now_ms;
    return ESP_GSP_OK;
}
