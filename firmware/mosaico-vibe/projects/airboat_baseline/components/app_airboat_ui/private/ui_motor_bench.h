// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "app_motor_control.h"
#include "esp_gsp.h"

/* GSP owner only; both handles are borrowed and outlive this view. */
typedef struct {
    esp_gsp_handle_t ui;
    app_motor_control_handle_t control;
    app_motor_control_bench_snapshot_t snapshot;
    app_motor_safety_snapshot_t safety;
    uint16_t duty;
    uint8_t shown_axis;
    bool open, dirty;
    const char *shown_status, *shown_hint, *shown_primary;
    bool shown_enabled;
} ui_motor_bench_t;

void ui_motor_bench_init(ui_motor_bench_t *view, esp_gsp_handle_t ui,
    app_motor_control_handle_t control);
esp_gsp_err_t ui_motor_bench_open(ui_motor_bench_t *view, bool open);
esp_gsp_err_t ui_motor_bench_tick(ui_motor_bench_t *view);
esp_gsp_err_t ui_motor_bench_event(ui_motor_bench_t *view, const esp_gsp_event_t *event);
