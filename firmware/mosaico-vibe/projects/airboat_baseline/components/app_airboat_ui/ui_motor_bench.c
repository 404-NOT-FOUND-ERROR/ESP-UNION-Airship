// SPDX-License-Identifier: Apache-2.0
#include "ui_motor_bench.h"
#include "bundle_gsp.h"
#include <stdio.h>
#include <string.h>

void ui_motor_bench_init(ui_motor_bench_t *v, esp_gsp_handle_t ui,
    app_motor_control_handle_t control)
{
    memset(v,0,sizeof(*v));
    v->ui = ui; v->control = control; v->duty = 100U; v->dirty = true;
}

esp_gsp_err_t ui_motor_bench_open(ui_motor_bench_t *v, bool open)
{
    if (v->open == open) return ESP_GSP_OK;
    v->open = open;
    v->dirty = true;
    if (open) v->duty = 100U;
    /* Entering never claims GPIOs; leaving posts priority stop. */
    return open || app_motor_control_post(v->control, APP_MOTOR_CONTROL_ACTION_DISARM) ==
        APP_MOTOR_CONTROL_OK ? ESP_GSP_OK : ESP_GSP_ERR_INVALID_STATE;
}

esp_gsp_err_t ui_motor_bench_tick(ui_motor_bench_t *v)
{
    if (!v->open) return ESP_GSP_OK;
    if (app_motor_control_read_bench(v->control, &v->snapshot) != APP_MOTOR_CONTROL_OK ||
        app_motor_control_read(v->control, &v->safety) != APP_MOTOR_CONTROL_OK)
        return ESP_GSP_ERR_INVALID_STATE;
    const app_motor_control_bench_snapshot_t *s = &v->snapshot;
    if (s->selected_axis > APP_MOTOR_CONTROL_BENCH_ALL) return ESP_GSP_ERR_INVALID_STATE;
    if (s->selected_axis != v->shown_axis) { v->duty = 100U; v->dirty = true; }
    const bool estop = v->safety.emergency_stop_latched;
    const char *status = s->fault ? "接口初始化失败" : estop ? "急停已锁定" :
        s->pulse_active ? (s->pulse_permille > 0 ? "正转点动" : "反转点动") :
        s->enabled ? "已准备 · 可以点动" : "待准备";
    const char *hint = s->fault ? "重启主机后重新准备" : estop ? "点复位，再点准备测试" :
        s->enabled ? "每次点动 0.2 秒，随后自动停止" : "先取下右侧 Interaction 模块";
    const char *primary = s->fault ? "重启后重试" : estop ? "复位" :
        s->enabled ? "停止测试" : "准备测试";
    const bool enabled = s->enabled && !s->pulse_active && !s->fault && !estop;
    esp_gsp_err_t err;
#define UPDATE(call) do { err = (call); if (err != ESP_GSP_OK) return err; } while (0)
    if (v->dirty || v->shown_status != status) UPDATE(gsp_airboat_bench_status_set_text(v->ui,status));
    if (v->dirty || v->shown_hint != hint) UPDATE(gsp_airboat_bench_hint_set_text(v->ui,hint));
    if (v->dirty || v->shown_primary != primary) UPDATE(gsp_airboat_bench_primary_set_text(v->ui,primary));
    if (v->dirty || v->shown_enabled != enabled) {
        UPDATE(gsp_airboat_bench_forward_set_enabled(v->ui,enabled));
        UPDATE(gsp_airboat_bench_reverse_set_enabled(v->ui,enabled));
    }
    if (v->dirty) {
        static const char *const ports[] = {
            "D1-A · GPIO46 / 47", "D1-B · GPIO11 / 10", "D2-A · GPIO38 / 5",
            "M1 + M2 + M3"
        };
        UPDATE(gsp_airboat_bench_port_set_text(v->ui, ports[s->selected_axis]));
        UPDATE(esp_gsp_component_set_visible(v->ui,GSP_AIRBOAT_OBJ_KEY_BENCH_AXIS_MARK1,s->selected_axis==0U));
        UPDATE(esp_gsp_component_set_visible(v->ui,GSP_AIRBOAT_OBJ_KEY_BENCH_AXIS_MARK2,s->selected_axis==1U));
        UPDATE(esp_gsp_component_set_visible(v->ui,GSP_AIRBOAT_OBJ_KEY_BENCH_AXIS_MARK3,s->selected_axis==2U));
        UPDATE(esp_gsp_component_set_visible(v->ui,GSP_AIRBOAT_OBJ_KEY_BENCH_AXIS_MARK4,s->selected_axis==APP_MOTOR_CONTROL_BENCH_ALL));
        char value[8];
        snprintf(value, sizeof(value), "%u%%", v->duty / 10U);
        UPDATE(gsp_airboat_bench_duty_set_text(v->ui,value));
    }
#undef UPDATE
    v->shown_status = status; v->shown_hint = hint; v->shown_primary = primary;
    v->shown_enabled = enabled;
    v->shown_axis = s->selected_axis;
    v->dirty = false;
    return ESP_GSP_OK;
}

esp_gsp_err_t ui_motor_bench_event(ui_motor_bench_t *v, const esp_gsp_event_t *event)
{
    if (!v->open) return ESP_GSP_OK;
    app_motor_control_action_t selection;
    if (gsp_airboat_event_is_bench_m1(event)) selection = APP_MOTOR_CONTROL_ACTION_BENCH_M1;
    else if (gsp_airboat_event_is_bench_m2(event)) selection = APP_MOTOR_CONTROL_ACTION_BENCH_M2;
    else if (gsp_airboat_event_is_bench_m3(event)) selection = APP_MOTOR_CONTROL_ACTION_BENCH_M3;
    else if (gsp_airboat_event_is_bench_all(event)) selection = APP_MOTOR_CONTROL_ACTION_BENCH_ALL;
    else selection = APP_MOTOR_CONTROL_ACTION_ARM;
    if (selection != APP_MOTOR_CONTROL_ACTION_ARM) {
        const app_motor_control_result_t r = app_motor_control_post(v->control, selection);
        return r == APP_MOTOR_CONTROL_OK || r == APP_MOTOR_CONTROL_INVALID_STATE ?
            ESP_GSP_OK : ESP_GSP_ERR_INVALID_STATE;
    }
    const uint16_t old = v->duty;
    if (gsp_airboat_event_is_bench_low(event) && v->duty > APP_MOTOR_CONTROL_DUTY_STEP)
        v->duty -= APP_MOTOR_CONTROL_DUTY_STEP;
    else if (gsp_airboat_event_is_bench_high(event) && v->duty < APP_MOTOR_CONTROL_MANUAL_MAX)
        v->duty += APP_MOTOR_CONTROL_DUTY_STEP;
    v->dirty = v->dirty || old != v->duty;
    app_motor_control_result_t result = APP_MOTOR_CONTROL_OK;
    if (gsp_airboat_event_is_bench_estop(event))
        result = app_motor_control_post(v->control, APP_MOTOR_CONTROL_ACTION_ESTOP);
    else if (gsp_airboat_event_is_bench_toggle(event)) {
        if (app_motor_control_read_bench(v->control,&v->snapshot) != APP_MOTOR_CONTROL_OK ||
            app_motor_control_read(v->control,&v->safety) != APP_MOTOR_CONTROL_OK)
            return ESP_GSP_ERR_INVALID_STATE;
        if (v->snapshot.fault) return ESP_GSP_OK;
        result = app_motor_control_post(v->control, v->safety.emergency_stop_latched ?
            APP_MOTOR_CONTROL_ACTION_CLEAR_ESTOP : v->snapshot.enabled ?
            APP_MOTOR_CONTROL_ACTION_DISARM : APP_MOTOR_CONTROL_ACTION_BENCH_PREPARE);
    } else if (gsp_airboat_event_is_bench_forward(event) || gsp_airboat_event_is_bench_reverse(event)) {
        result = app_motor_control_bench_pulse_axis(v->control, v->snapshot.selected_axis, (int16_t)(
            gsp_airboat_event_is_bench_reverse(event) ? -(int)v->duty : v->duty));
    }
    /* Pending priority stops can reject new pulses without a view failure. */
    return result == APP_MOTOR_CONTROL_OK || result == APP_MOTOR_CONTROL_INVALID_STATE ?
        ESP_GSP_OK : ESP_GSP_ERR_INVALID_STATE;
}
