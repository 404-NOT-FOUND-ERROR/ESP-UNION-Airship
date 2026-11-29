// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "esp_gsp.h"
#include "app_network.h"
#include "app_xiaozhi.h"
typedef struct app_connection_view *app_connection_view_handle_t;
esp_gsp_err_t app_connection_view_create(esp_gsp_handle_t ui,app_network_handle_t network,
    app_xiaozhi_handle_t session,app_connection_view_handle_t *out);
esp_gsp_err_t app_connection_view_tick(app_connection_view_handle_t view,bool visible);
void app_connection_view_action(app_connection_view_handle_t view,unsigned action);
void app_connection_view_read(app_connection_view_handle_t view,app_network_snapshot_t *net,app_xiaozhi_snapshot_t *chat);
void app_connection_view_destroy(app_connection_view_handle_t *view);
