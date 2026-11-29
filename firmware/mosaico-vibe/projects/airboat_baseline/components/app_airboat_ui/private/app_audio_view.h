// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "app_audio.h"
#include "esp_gsp.h"
typedef struct app_audio_view *app_audio_view_handle_t;
esp_gsp_err_t app_audio_view_create(esp_gsp_handle_t ui, app_audio_handle_t audio, app_audio_view_handle_t *out);
void app_audio_view_set_open(app_audio_view_handle_t view, bool open);
esp_gsp_err_t app_audio_view_tick(app_audio_view_handle_t view);
void app_audio_view_action(app_audio_view_handle_t view, app_audio_action_t action);
void app_audio_view_read(app_audio_view_handle_t view, app_audio_snapshot_t *out);
esp_gsp_err_t app_audio_view_destroy(app_audio_view_handle_t *view);
