// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "esp_gsp.h"
#include "app_expression_player.h"

typedef struct app_expression_view *app_expression_view_handle_t;
esp_gsp_err_t app_expression_view_create(esp_gsp_handle_t ui, app_expression_view_handle_t *out);
esp_gsp_err_t app_expression_view_destroy(app_expression_view_handle_t *view);
esp_gsp_err_t app_expression_view_set_home(app_expression_view_handle_t view, bool home, uint32_t now_ms);
/** Release after the outgoing home animation; the owner/player remain alive. */
esp_gsp_err_t app_expression_view_release_canvas(app_expression_view_handle_t view);
esp_gsp_err_t app_expression_view_play(app_expression_view_handle_t view, const char *emote, bool listen, uint32_t now_ms);
esp_gsp_err_t app_expression_view_cancel(app_expression_view_handle_t view, uint32_t now_ms);
esp_gsp_err_t app_expression_view_tick(app_expression_view_handle_t view, uint32_t now_ms);
void app_expression_view_read(app_expression_view_handle_t view, app_expression_player_snapshot_t *out);
