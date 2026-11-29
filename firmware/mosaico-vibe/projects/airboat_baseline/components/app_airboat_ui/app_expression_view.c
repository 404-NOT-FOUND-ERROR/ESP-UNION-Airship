// SPDX-License-Identifier: Apache-2.0
#include "app_expression_view.h"
#include "ui_face_raster.h"
#include <stdlib.h>
#include <inttypes.h>
#include "app_airboat_clock.h"
#include "ui_layout.h"
#ifdef ESP_PLATFORM
#include "esp_log.h"
#endif
#define GSP_BUNDLE_ENABLE_RAW_IDS
#include "bundle_gsp.h"



struct app_expression_view {
    esp_gsp_handle_t ui;
    ui_face_raster_t player;
    bool home;
    bool attached;
    app_expression_player_snapshot_t snapshot;
    esp_gsp_err_t error;
    uint64_t frame_draw_us, interval_draw_us;
    uint32_t frame_pixels, measured_frames, max_frame_us, last_log_ms;
};

static void draw_face(const esp_gsp_canvas_surface_t *surface, void *context)
{
    struct app_expression_view *view = context;
    if (surface->pixel_format != ESP_GSP_CANVAS_PIXEL_RGB565) return;
    const uint64_t began=app_airboat_clock_now_us();
    if (!ui_face_raster_draw(view->player,
        surface->x, surface->y, surface->width, surface->height,
        surface->pixels, surface->stride_bytes)) view->error = ESP_GSP_ERR_INVALID_STATE;
    view->frame_draw_us+=app_airboat_clock_now_us()-began;
    view->frame_pixels+=(uint32_t)surface->width*surface->height;
    if(view->frame_pixels>=AIRBOAT_FACE_WIDTH*AIRBOAT_FACE_HEIGHT) {
        view->interval_draw_us+=view->frame_draw_us;
        if(view->frame_draw_us>view->max_frame_us)view->max_frame_us=(uint32_t)view->frame_draw_us;
        ++view->measured_frames;view->frame_pixels=0;view->frame_draw_us=0;
    }
}

esp_gsp_err_t app_expression_view_create(esp_gsp_handle_t ui, app_expression_view_handle_t *out)
{
    if (ui == NULL || out == NULL || *out != NULL) return ESP_GSP_ERR_INVALID_ARG;
    struct app_expression_view *view = calloc(1U, sizeof(*view));
    if (view == NULL) return ESP_GSP_ERR_NO_MEM;
    view->ui = ui;
    view->player = ui_face_raster_create(app_airboat_clock_now_ms());
    if (view->player == NULL) { free(view); return ESP_GSP_ERR_NO_MEM; }
    *out = view;
    return ESP_GSP_OK;
}

esp_gsp_err_t app_expression_view_set_home(app_expression_view_handle_t view, bool home, uint32_t now_ms)
{
    if (view == NULL) return ESP_GSP_ERR_INVALID_ARG;
    if (home == view->home && view->attached) return view->error;
    view->frame_pixels=0;view->frame_draw_us=0;
    if (!ui_face_raster_active(view->player, home, now_ms)) return ESP_GSP_ERR_INVALID_STATE;
    view->home = home;
    if (home && !view->attached) {
        view->error = esp_gsp_canvas_set_draw_cb(view->ui, GSP_AIRBOAT_BIND_FACE, draw_face, view);
        view->attached = view->error == ESP_GSP_OK;
    } else if (home) {
        view->error = esp_gsp_canvas_invalidate(view->ui, GSP_AIRBOAT_BIND_FACE);
    }
    return view->error;
}

esp_gsp_err_t app_expression_view_release_canvas(app_expression_view_handle_t view)
{
    if (!view || view->home) return ESP_GSP_ERR_INVALID_ARG;
    if (!view->attached) return ESP_GSP_OK;
    view->error = esp_gsp_canvas_stop(view->ui, GSP_AIRBOAT_BIND_FACE);
    if (view->error == ESP_GSP_OK) view->attached = false;
    return view->error;
}

esp_gsp_err_t app_expression_view_play(app_expression_view_handle_t view, const char *emote, bool listen, uint32_t now_ms)
{
    if (view == NULL || !view->home) return ESP_GSP_ERR_INVALID_STATE;
    const bool ok = ui_face_raster_command(view->player,listen?UI_FACE_LISTEN:UI_FACE_PLAY,emote,now_ms);
    if (!ok) return ESP_GSP_ERR_INVALID_STATE;
    return esp_gsp_canvas_invalidate(view->ui, GSP_AIRBOAT_BIND_FACE);
}

esp_gsp_err_t app_expression_view_cancel(app_expression_view_handle_t view, uint32_t now_ms)
{
    if (view == NULL || !ui_face_raster_command(view->player,UI_FACE_CANCEL,NULL,now_ms)) return ESP_GSP_ERR_INVALID_STATE;
    return esp_gsp_canvas_invalidate(view->ui, GSP_AIRBOAT_BIND_FACE);
}

esp_gsp_err_t app_expression_view_tick(app_expression_view_handle_t view, uint32_t now_ms)
{
    if (view == NULL) return ESP_GSP_ERR_INVALID_ARG;
    if (ui_face_raster_poll(view->player, now_ms))
        view->error = esp_gsp_canvas_invalidate(view->ui, GSP_AIRBOAT_BIND_FACE);
    ui_face_raster_read(view->player, &view->snapshot);
    if (view->snapshot.failed) view->error = ESP_GSP_ERR_INVALID_STATE;
#ifdef ESP_PLATFORM
    if(view->home && (uint32_t)(now_ms-view->last_log_ms)>=5000U && view->measured_frames) {
        ESP_LOGI("airboat_face","Square Pop copied_frames=%" PRIu32 " mean_copy_us=%" PRIu64
            " max_copy_us=%" PRIu32 " semantic=%s frame=%u listen=%d",
            view->measured_frames,view->interval_draw_us/view->measured_frames,view->max_frame_us,
            view->snapshot.emote,view->snapshot.frame,view->snapshot.listening);
        view->measured_frames=0;view->interval_draw_us=0;view->max_frame_us=0;view->last_log_ms=now_ms;
    }
#endif
    return view->error;
}

void app_expression_view_read(app_expression_view_handle_t view, app_expression_player_snapshot_t *out)
{
    if (view != NULL) ui_face_raster_read(view->player, out);
}

esp_gsp_err_t app_expression_view_destroy(app_expression_view_handle_t *handle)
{
    if (handle == NULL) return ESP_GSP_ERR_INVALID_ARG;
    struct app_expression_view *view = *handle;
    if (view == NULL) return ESP_GSP_OK;
    if (view->attached) {
        esp_gsp_err_t err = esp_gsp_canvas_stop(view->ui, GSP_AIRBOAT_BIND_FACE);
        if (err != ESP_GSP_OK) return err;
        /* The callback context may be freed only after the queued stop has drained. */
        err = esp_gsp_flush(view->ui, 1000U);
        if (err != ESP_GSP_OK) return err;
    }
    if (!ui_face_raster_destroy(&view->player)) return ESP_GSP_ERR_TIMEOUT;
    free(view);
    *handle = NULL;
    return ESP_GSP_OK;
}
