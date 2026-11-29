// SPDX-License-Identifier: Apache-2.0
#include "app_audio_view.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define GSP_BUNDLE_ENABLE_RAW_IDS
#include "bundle_gsp.h"

#define LEVEL_COLUMNS 48U
struct app_audio_view {
    esp_gsp_handle_t ui;
    app_audio_handle_t audio;
    app_audio_snapshot_t snapshot;
    uint16_t levels[LEVEL_COLUMNS];
    uint32_t progress;
    const char *last_status;
    char last_time[48];
    bool open;
    bool attached;
    bool dirty;
    app_audio_result_t action_error;
    esp_gsp_err_t canvas_error;
    bool owns_service;
};

static void draw_levels(const esp_gsp_canvas_surface_t *surface, void *context)
{
    struct app_audio_view *v = context;
    if (surface->pixel_format != ESP_GSP_CANVAS_PIXEL_RGB565) return;
    const uint16_t accent = v->snapshot.state == APP_AUDIO_RECORDING ? 0xFA60U : 0xFA60U;
    for (int32_t y = 0; y < surface->height; ++y) {
        uint16_t *row = (uint16_t *)((uint8_t *)surface->pixels + (size_t)y * surface->stride_bytes);
        const int32_t py = surface->y + y;
        for (int32_t x = 0; x < surface->width; ++x) {
            const int32_t px = surface->x + x;
            const unsigned col = (unsigned)px / 9U;
            const int height = col < LEVEL_COLUMNS ? 3 + (int)v->levels[col] * 64 / 1000 : 3;
            const bool bar = col < LEVEL_COLUMNS && px % 9 < 5 && abs(py - 40) < height / 2 + 1;
            row[x] = bar ? (height > 3 ? accent : 0x4208U) : 0x0000U;
        }
    }
}

static const char *status_text(const struct app_audio_view *v)
{
    if (v->snapshot.state == APP_AUDIO_ERROR) return "TAP CLEAR TO RETRY";
    if (v->action_error == APP_AUDIO_BUSY) return "FINISH OR TAP STOP";
    if (v->action_error == APP_AUDIO_INVALID_STATE) return "RECORD A VOICE FIRST";
    switch (v->snapshot.state) {
    case APP_AUDIO_RECORDING: return "RECORDING";
    case APP_AUDIO_PLAYING: return "PLAYING";
    case APP_AUDIO_DRAINING: return "FINISHING";
    case APP_AUDIO_ERROR: return "TAP CLEAR TO RETRY";
    default: return v->snapshot.ready ? "READY TO PLAY" : "READY TO RECORD";
    }
}

esp_gsp_err_t app_audio_view_create(esp_gsp_handle_t ui, app_audio_handle_t audio, app_audio_view_handle_t *out)
{
    if (ui == NULL || out == NULL || *out != NULL) return ESP_GSP_ERR_INVALID_ARG;
    struct app_audio_view *v = calloc(1U, sizeof(*v));
    if (v == NULL) return ESP_GSP_ERR_NO_MEM;
    v->ui = ui;
    v->audio = audio;
    v->owns_service = audio == NULL;
    if (v->owns_service && app_audio_create(&v->audio) != APP_AUDIO_OK) { free(v); return ESP_GSP_ERR_NO_MEM; }
    *out = v;
    return ESP_GSP_OK;
}

void app_audio_view_set_open(app_audio_view_handle_t v, bool open)
{
    if (v == NULL || v->open == open) return;
    v->open = open;
    v->action_error = APP_AUDIO_OK;
    if (!open) {
        (void)app_audio_post(v->audio, APP_AUDIO_STOP);
        if (v->attached) {
            v->canvas_error = esp_gsp_canvas_stop(v->ui, GSP_AIRBOAT_BIND_AUDIO_LEVEL);
            if (v->canvas_error == ESP_GSP_OK) v->attached = false;
        }
    } else v->dirty = true;
}

void app_audio_view_action(app_audio_view_handle_t v, app_audio_action_t action)
{
    if (v == NULL || !v->open) return;
    v->action_error = app_audio_post(v->audio, action == APP_AUDIO_PLAY ? APP_AUDIO_PLAY_OPUS : action);
    if ((action == APP_AUDIO_RECORD || action == APP_AUDIO_CLEAR) && v->action_error == APP_AUDIO_OK) {
        memset(v->levels, 0, sizeof(v->levels));
        v->dirty = true;
    }
}

esp_gsp_err_t app_audio_view_tick(app_audio_view_handle_t v)
{
    if (v == NULL) return ESP_GSP_ERR_INVALID_ARG;
    if (v->canvas_error != ESP_GSP_OK) return v->canvas_error;
    const app_audio_state_t previous = v->snapshot.state;
    if (app_audio_read(v->audio, &v->snapshot) != APP_AUDIO_OK) return ESP_GSP_ERR_INVALID_STATE;
    if (previous != v->snapshot.state) v->action_error = APP_AUDIO_OK;
    if (!v->open) return ESP_GSP_OK;
    if (!v->attached) {
        const esp_gsp_err_t err = esp_gsp_canvas_set_draw_cb(v->ui, GSP_AIRBOAT_BIND_AUDIO_LEVEL, draw_levels, v);
        if (err != ESP_GSP_OK) return err;
        v->attached = true;
    }
    if (v->snapshot.progress_ms != v->progress) {
        memmove(v->levels, v->levels + 1U, (LEVEL_COLUMNS - 1U) * sizeof(v->levels[0]));
        v->levels[LEVEL_COLUMNS - 1U] = v->snapshot.peak_permille;
        v->progress = v->snapshot.progress_ms;
        v->dirty = true;
    }
    if (v->dirty) {
        const esp_gsp_err_t err = esp_gsp_canvas_invalidate(v->ui, GSP_AIRBOAT_BIND_AUDIO_LEVEL);
        if (err != ESP_GSP_OK) return err;
        v->dirty = false;
    }
    const char *status = status_text(v);
    if (status != v->last_status) {
        const esp_gsp_err_t err = gsp_airboat_audio_status_set_text(v->ui, status);
        if (err != ESP_GSP_OK) return err;
        v->last_status = status;
    }
    const uint32_t total = v->snapshot.state == APP_AUDIO_RECORDING ? APP_AUDIO_RECORD_MS : v->snapshot.recorded_ms;
    char text[48];
    snprintf(text, sizeof(text), "%u.%u / %u.%u s",
             (unsigned)(v->snapshot.progress_ms / 1000U), (unsigned)(v->snapshot.progress_ms % 1000U / 100U),
             (unsigned)(total / 1000U), (unsigned)(total % 1000U / 100U));
    if (strcmp(text, v->last_time) != 0) {
        const esp_gsp_err_t err = gsp_airboat_audio_time_set_text(v->ui, text);
        if (err != ESP_GSP_OK) return err;
        memcpy(v->last_time, text, strlen(text) + 1U);
    }
    return ESP_GSP_OK;
}

void app_audio_view_read(app_audio_view_handle_t v, app_audio_snapshot_t *out)
{
    if (v != NULL && out != NULL) *out = v->snapshot;
}

esp_gsp_err_t app_audio_view_destroy(app_audio_view_handle_t *handle)
{
    if (handle == NULL) return ESP_GSP_ERR_INVALID_ARG;
    struct app_audio_view *v = *handle;
    if (v == NULL) return ESP_GSP_OK;
    if (v->attached) {
        esp_gsp_err_t err = esp_gsp_canvas_stop(v->ui, GSP_AIRBOAT_BIND_AUDIO_LEVEL);
        if (err != ESP_GSP_OK) return err;
        err = esp_gsp_flush(v->ui, 1000U);
        if (err != ESP_GSP_OK) return err;
    }
    if (v->owns_service) {
        if (app_audio_destroy(&v->audio) != APP_AUDIO_OK) return ESP_GSP_ERR_INVALID_STATE;
    } else if (app_audio_post(v->audio, APP_AUDIO_STOP) != APP_AUDIO_OK) return ESP_GSP_ERR_INVALID_STATE;
    free(v);
    *handle = NULL;
    return ESP_GSP_OK;
}
