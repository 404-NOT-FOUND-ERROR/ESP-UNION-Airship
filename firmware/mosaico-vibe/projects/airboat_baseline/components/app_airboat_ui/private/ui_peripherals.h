// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "esp_gsp.h"
#include "app_peripherals.h"
typedef struct {
    esp_gsp_handle_t ui;
    app_peripherals_handle_t owner;
    app_peripherals_snapshot_t snapshot;
    uint32_t shown_ms;
    bool open, dirty;
} ui_peripherals_t;
void ui_peripherals_init(ui_peripherals_t *, esp_gsp_handle_t, app_peripherals_handle_t);
void ui_peripherals_open(ui_peripherals_t *, bool);
esp_gsp_err_t ui_peripherals_tick(ui_peripherals_t *, uint32_t now_ms);
void ui_peripherals_toggle(ui_peripherals_t *);
void ui_peripherals_servo_test(ui_peripherals_t *);
