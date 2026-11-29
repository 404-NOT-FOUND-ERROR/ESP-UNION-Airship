// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "app_remote.h"
#include "esp_gsp.h"

/* All UI access stays on the existing GSP owner; service is borrowed. */
typedef struct {
    esp_gsp_handle_t ui;
    app_remote_handle_t service;
    app_remote_snapshot_t snapshot;
    char status[80], url[40], code[7];
    bool button_open;
} ui_remote_t;

void ui_remote_init(ui_remote_t *view, esp_gsp_handle_t ui, app_remote_handle_t service);
esp_gsp_err_t ui_remote_tick(ui_remote_t *view);
void ui_remote_close(ui_remote_t *view);
void ui_remote_toggle(ui_remote_t *view);
