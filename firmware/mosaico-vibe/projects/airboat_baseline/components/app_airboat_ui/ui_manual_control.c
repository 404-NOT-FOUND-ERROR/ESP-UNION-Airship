// SPDX-License-Identifier: Apache-2.0
#include "ui_manual_control.h"
#include "ui_layout.h"
#include "bundle_gsp.h"
#include <stdio.h>
#include <string.h>

static void release(ui_manual_control_t *v)
{
    if (v->held)
        (void)app_motor_control_post(v->control, APP_MOTOR_CONTROL_ACTION_MANUAL_RELEASE);
    v->held = false;
    v->dirty = true;
}

static bool read_state(ui_manual_control_t *v)
{
    return app_motor_control_read_manual(v->control, &v->snapshot) == APP_MOTOR_CONTROL_OK &&
        app_motor_control_read(v->control, &v->safety) == APP_MOTOR_CONTROL_OK;
}

static int hit(int32_t x, int32_t y)
{
    for (int row = 0; row < 3; ++row) {
        const int top = AIRBOAT_MANUAL_PAD_Y + row * AIRBOAT_MANUAL_PAD_STEP;
        if (y < top || y >= top + AIRBOAT_MANUAL_PAD_HEIGHT) continue;
        for (int col = 0; col < 2; ++col) {
            const int left = AIRBOAT_MANUAL_PAD_X + col * AIRBOAT_MANUAL_PAD_COLUMN;
            if (x >= left && x < left + AIRBOAT_MANUAL_PAD_WIDTH) return row * 2 + col;
        }
    }
    return -1;
}

static bool send_command(ui_manual_control_t *v)
{
    app_motor_control_manual_command_t p = {
        .source = APP_MOTOR_CONTROL_SOURCE_TOUCH, .epoch = v->epoch,
        .valid_for_ms = APP_MOTOR_SAFETY_COMMAND_TIMEOUT_MS,
    };
    if (++v->sequence == 0) ++v->sequence;
    p.sequence = v->sequence;
    p.axis[v->pad / 2] = (int16_t)((v->pad % 2) ? v->duty : -(int)v->duty);
    return app_motor_control_manual_submit(v->control, &p) == APP_MOTOR_CONTROL_OK;
}

void ui_manual_control_init(ui_manual_control_t *v, esp_gsp_handle_t ui, app_motor_control_handle_t control)
{
    memset(v, 0, sizeof(*v));
    v->ui = ui; v->control = control; v->duty = 100; v->pad = v->shown_pad = -1; v->dirty = true;
}

esp_gsp_err_t ui_manual_control_open(ui_manual_control_t *v, bool open)
{
    if (v->open == open) return ESP_GSP_OK;
    v->open = open;
    v->held = v->captured = false;
    v->pad = -1; v->duty = 100; v->dirty = true;
    /* Open is inert; close invalidates the control token before navigation. */
    return open || app_motor_control_post(v->control, APP_MOTOR_CONTROL_ACTION_DISARM) ==
        APP_MOTOR_CONTROL_OK ? ESP_GSP_OK : ESP_GSP_ERR_INVALID_STATE;
}

bool ui_manual_control_pointer(ui_manual_control_t *v, int32_t x, int32_t y, bool pressed, bool new_press)
{
    if (!v->open) return false;
    if (new_press && hit(x, y) >= 0) {
        v->captured = true;
        v->pad = (int8_t)hit(x, y);
        if (read_state(v) && v->snapshot.enabled && !v->snapshot.fault && !v->safety.emergency_stop_latched) {
            v->epoch = v->snapshot.epoch;
            v->sequence = v->snapshot.sequence;
            v->held = true;
            if (!send_command(v)) release(v);
        }
        v->dirty = true;
    }
    const bool consumed = v->captured;
    if (v->captured && (!pressed || hit(x, y) != v->pad)) release(v);
    if (!pressed) { v->captured = false; v->pad = -1; }
    return consumed;
}

esp_gsp_err_t ui_manual_control_tick(ui_manual_control_t *v)
{
    if (!v->open) return ESP_GSP_OK;
    if (!read_state(v)) return ESP_GSP_ERR_INVALID_STATE;
    if (v->held && (!v->snapshot.enabled || v->snapshot.epoch != v->epoch || v->snapshot.fault)) release(v);
    if (v->held && !send_command(v)) release(v);
    const bool estop = v->safety.emergency_stop_latched;
    const char *primary = v->snapshot.fault ? "重启后重试" : estop ? "复位" : v->snapshot.enabled ? "停止" : "准备";
    if (v->snapshot.fault) snprintf(v->status, sizeof(v->status), "接口初始化失败");
    else if (estop) snprintf(v->status, sizeof(v->status), "急停已锁定");
    else if (v->held) snprintf(v->status, sizeof(v->status), "M%d · %s %u%%", v->pad/2+1,
        v->pad%2 ? "正转" : "反转", v->duty/10U);
    else snprintf(v->status, sizeof(v->status), "%s", v->snapshot.enabled ? "已准备" :
        v->snapshot.timed_out ? "动作已停止 · 请准备" : "待准备");
    esp_gsp_err_t err;
#define UPDATE(call) do { err = (call); if (err != ESP_GSP_OK) return err; } while (0)
    if (strcmp(v->status, v->shown_status) || v->dirty) {
        UPDATE(gsp_airboat_manual_status_set_text(v->ui, v->status));
        memcpy(v->shown_status, v->status, sizeof(v->status));
    }
    if (v->dirty || v->shown_primary != primary) UPDATE(gsp_airboat_manual_primary_set_text(v->ui, primary));
    const int8_t pad = v->held ? v->pad : -1;
    if (v->dirty || v->shown_pad != pad) {
        static const uint32_t keys[] = {
            GSP_AIRBOAT_OBJ_KEY_MANUAL_ACTIVE0, GSP_AIRBOAT_OBJ_KEY_MANUAL_ACTIVE1,
            GSP_AIRBOAT_OBJ_KEY_MANUAL_ACTIVE2, GSP_AIRBOAT_OBJ_KEY_MANUAL_ACTIVE3,
            GSP_AIRBOAT_OBJ_KEY_MANUAL_ACTIVE4, GSP_AIRBOAT_OBJ_KEY_MANUAL_ACTIVE5,
        };
        for (unsigned i = 0; i < 6; ++i) UPDATE(esp_gsp_component_set_visible(v->ui, keys[i], pad == (int)i));
    }
    if (v->dirty) {
        char value[8];
        snprintf(value, sizeof(value), "%u%%", v->duty / 10U);
        UPDATE(gsp_airboat_manual_duty_set_text(v->ui, value));
    }
#undef UPDATE
    v->shown_pad = pad; v->shown_primary = primary; v->dirty = false;
    return ESP_GSP_OK;
}

esp_gsp_err_t ui_manual_control_event(ui_manual_control_t *v, const esp_gsp_event_t *event)
{
    if (!v->open) return ESP_GSP_OK;
    uint16_t duty = v->duty;
    if (gsp_airboat_event_is_manual_low(event) && duty > APP_MOTOR_CONTROL_DUTY_STEP)
        duty -= APP_MOTOR_CONTROL_DUTY_STEP;
    else if (gsp_airboat_event_is_manual_high(event) && duty < APP_MOTOR_CONTROL_MANUAL_MAX)
        duty += APP_MOTOR_CONTROL_DUTY_STEP;
    if (duty != v->duty) { release(v); v->duty = duty; v->dirty = true; }
    app_motor_control_action_t action;
    if (gsp_airboat_event_is_manual_estop(event)) action = APP_MOTOR_CONTROL_ACTION_ESTOP;
    else if (gsp_airboat_event_is_manual_toggle(event)) {
        if (!read_state(v)) return ESP_GSP_ERR_INVALID_STATE;
        if (v->snapshot.fault) return ESP_GSP_OK;
        action = v->safety.emergency_stop_latched ? APP_MOTOR_CONTROL_ACTION_CLEAR_ESTOP :
            v->snapshot.enabled ? APP_MOTOR_CONTROL_ACTION_DISARM : APP_MOTOR_CONTROL_ACTION_MANUAL_PREPARE;
    } else return ESP_GSP_OK;
    v->held = false; v->dirty = true;
    const app_motor_control_result_t r = app_motor_control_post(v->control, action);
    return r == APP_MOTOR_CONTROL_OK || r == APP_MOTOR_CONTROL_INVALID_STATE ? ESP_GSP_OK : ESP_GSP_ERR_INVALID_STATE;
}
