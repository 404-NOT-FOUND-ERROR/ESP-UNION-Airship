// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "app_motor_control.h"
#include "esp_gsp.h"

/* One GSP owner; borrows the boot-lifetime control service. */
typedef struct {
    esp_gsp_handle_t ui;
    app_motor_control_handle_t control;
    app_motor_control_manual_snapshot_t snapshot;
    app_motor_safety_snapshot_t safety;
    uint32_t epoch, sequence;
    uint16_t duty;
    int8_t pad, shown_pad;
    bool open, captured, held, dirty;
    const char *shown_primary;
    char status[64], shown_status[64];
} ui_manual_control_t;

void ui_manual_control_init(ui_manual_control_t *view, esp_gsp_handle_t ui, app_motor_control_handle_t control);
esp_gsp_err_t ui_manual_control_open(ui_manual_control_t *view, bool open);
esp_gsp_err_t ui_manual_control_tick(ui_manual_control_t *view);
esp_gsp_err_t ui_manual_control_event(ui_manual_control_t *view, const esp_gsp_event_t *event);
/** Returns true for a gesture captured by a pad, including its release/cancel. */
bool ui_manual_control_pointer(ui_manual_control_t *view, int32_t x, int32_t y, bool pressed, bool new_press);
