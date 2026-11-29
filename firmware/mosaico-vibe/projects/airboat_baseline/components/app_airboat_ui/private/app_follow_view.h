// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "app_person_follow.h"
#include "esp_gsp.h"

typedef struct app_follow_view *app_follow_view_handle_t;

esp_gsp_err_t app_follow_view_create(esp_gsp_handle_t ui, app_follow_view_handle_t *out);
void app_follow_view_open(app_follow_view_handle_t view);
void app_follow_view_close(app_follow_view_handle_t view);
void app_follow_view_tick(app_follow_view_handle_t view);
void app_follow_view_select(app_follow_view_handle_t view, int32_t x, int32_t y);
const char *app_follow_view_status(app_follow_view_handle_t view);
void app_follow_view_read(app_follow_view_handle_t view, app_person_follow_snapshot_t *out);
/** Retry after pending worker completion; callbacks must already be quiescent. */
esp_gsp_err_t app_follow_view_destroy(app_follow_view_handle_t *view);
