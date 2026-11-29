// SPDX-License-Identifier: Apache-2.0
#include "app_follow_view.h"

#include <stdlib.h>

#include "app_airboat_clock.h"
#include "app_follow_source.h"
#define GSP_BUNDLE_ENABLE_RAW_IDS
#include "bundle_gsp.h"

#include "ui_layout.h"
#define PREVIEW_ORANGE UINT16_C(0xfa60)
#define PREVIEW_WHITE UINT16_C(0xef7c)
#define PREVIEW_BACKGROUND UINT16_C(0x1082)
#define PREVIEW_JOIN_LIMIT_MS 4000U

_Static_assert(AIRBOAT_PREVIEW_WIDTH * APP_VISION_PREVIEW_HEIGHT ==
               AIRBOAT_PREVIEW_HEIGHT * APP_VISION_PREVIEW_WIDTH, "Preview must fit without cropping or stretching");

struct app_follow_view {
    esp_gsp_handle_t ui;
    app_vision_handle_t source;
    app_vision_snapshot_t source_snapshot;
    app_vision_preview_t displayed;
    app_vision_preview_t incoming;
    app_person_follow_snapshot_t target;
    app_person_follow_mapping_t mapping;
    app_person_follow_rect_t boxes[APP_PERSON_FOLLOW_BOX_CAPACITY];
    app_person_follow_rect_t screen_boxes[APP_PERSON_FOLLOW_BOX_CAPACITY];
    uint8_t screen_box_count;
    uint32_t epoch;
    uint32_t opened_ms;
    bool wanted;
    bool closing;
    bool canvas_active;
    esp_err_t error;
    esp_gsp_err_t gsp_error;
};

static void draw_preview(const esp_gsp_canvas_surface_t *surface, void *context)
{
    const struct app_follow_view *view = context;
    if (surface->pixel_format != ESP_GSP_CANVAS_PIXEL_RGB565) return;
    for (uint32_t row = 0U; row < surface->height; ++row) {
        uint16_t *dest = (uint16_t *)((uint8_t *)surface->pixels + row * surface->stride_bytes);
        const uint32_t y = surface->y + row;
        for (uint32_t col = 0U; col < surface->width; ++col) {
            const uint32_t x = surface->x + col;
            uint16_t pixel = PREVIEW_BACKGROUND;
            if (view->displayed.pixels != NULL && x < AIRBOAT_PREVIEW_WIDTH &&
                y < AIRBOAT_PREVIEW_HEIGHT) {
                pixel = view->displayed.pixels[
                    (y * APP_VISION_PREVIEW_HEIGHT / AIRBOAT_PREVIEW_HEIGHT) * APP_VISION_PREVIEW_WIDTH +
                     x * APP_VISION_PREVIEW_WIDTH / AIRBOAT_PREVIEW_WIDTH];
            }
            for (unsigned i = 0U; i < view->screen_box_count; ++i) {
                const app_person_follow_rect_t box = view->screen_boxes[i];
                const int32_t gx = (int32_t)x + AIRBOAT_PREVIEW_X;
                const int32_t gy = (int32_t)y + AIRBOAT_PREVIEW_Y;
                if (gx >= box.x1 && gx < box.x2 && gy >= box.y1 && gy < box.y2 &&
                    (gx < box.x1 + 2 || gx >= box.x2 - 2 || gy < box.y1 + 2 || gy >= box.y2 - 2)) {
                    pixel = (int8_t)i == view->target.selected_index ? PREVIEW_ORANGE : PREVIEW_WHITE;
                }
            }
            dest[col] = pixel;
        }
    }
}

static void update_boxes(struct app_follow_view *view)
{
    view->screen_box_count = 0U;
    for (uint8_t i = 0U; i < view->target.box_count; ++i) {
        if (!app_person_follow_map_box(&view->mapping, view->target.boxes[i].box,
                                       &view->screen_boxes[i])) break;
        ++view->screen_box_count;
    }
}

static bool release_frame(struct app_follow_view *view, app_vision_preview_t *frame)
{
    if (frame->pixels == NULL) return true;
    const esp_err_t err = app_vision_release_preview(view->source, frame);
    if (err != ESP_OK) {
        if (view->error == ESP_OK) view->error = err;
        return false;
    }
    frame->pixels = NULL;
    return true;
}

static void stop_canvas(struct app_follow_view *view)
{
    if (!view->canvas_active) return;
    view->gsp_error = esp_gsp_canvas_stop(view->ui, GSP_AIRBOAT_BIND_PREVIEW);
    if (view->gsp_error == ESP_GSP_OK) view->canvas_active = false;
}

static void expire_target(struct app_follow_view *view, int64_t now_ms)
{
    if (!app_person_follow_tick(&view->target, now_ms, APP_PERSON_FOLLOW_MAX_AGE_MS)) return;
    update_boxes(view);
    if (now_ms < view->target.acquired_after_ms ||
        now_ms - view->target.acquired_after_ms > APP_PERSON_FOLLOW_MAX_AGE_MS) {
        (void)release_frame(view, &view->displayed);
    }
    if (view->canvas_active) {
        view->gsp_error = esp_gsp_canvas_invalidate(view->ui, GSP_AIRBOAT_BIND_PREVIEW);
    }
}

esp_gsp_err_t app_follow_view_create(esp_gsp_handle_t ui, app_follow_view_handle_t *out)
{
    if (ui == NULL || out == NULL || *out != NULL) return ESP_GSP_ERR_INVALID_ARG;
    struct app_follow_view *view = calloc(1U, sizeof(*view));
    if (view == NULL) return ESP_GSP_ERR_NO_MEM;
    view->ui = ui;
    app_person_follow_init(&view->target);
    *out = view;
    return ESP_GSP_OK;
}

void app_follow_view_open(app_follow_view_handle_t view)
{
    if (view == NULL || view->wanted) return;
    view->wanted = true;
    view->opened_ms = app_airboat_clock_now_ms();
    // Failed cleanup retains its source; a supported clean reopen gets a new epoch.
    if (view->source == NULL && !view->canvas_active) {
        view->error = ESP_OK;
        view->gsp_error = ESP_GSP_OK;
    }
}

void app_follow_view_close(app_follow_view_handle_t view)
{
    if (view == NULL) return;
    view->wanted = false;
    view->closing = view->source != NULL;
    // Canvas callbacks and these leases are serialized on the GSP owner loop.
    stop_canvas(view);
    (void)release_frame(view, &view->displayed);
    (void)release_frame(view, &view->incoming);
    app_person_follow_reset(&view->target);
    view->screen_box_count = 0U;
}

static void poll_closing(struct app_follow_view *view)
{
    stop_canvas(view);
    if (!release_frame(view, &view->displayed) || !release_frame(view, &view->incoming)) return;
    const esp_err_t err = app_vision_stop(view->source, 0U);
    if (err == ESP_ERR_TIMEOUT) return;
    if (err != ESP_OK) { view->error = err; return; }
    if (view->canvas_active) return;
    const esp_err_t destroy_err = app_vision_destroy(&view->source);
    if (destroy_err != ESP_OK) { view->error = destroy_err; return; }
    view->closing = false;
    // A user may already have requested re-entry while the old worker stopped.
    if (view->wanted) view->error = ESP_OK;
}

static void fail_source(struct app_follow_view *view, esp_err_t error)
{
    view->error = error != ESP_OK ? error : ESP_FAIL;
    app_follow_view_close(view);
}

void app_follow_view_tick(app_follow_view_handle_t view)
{
    if (view == NULL) return;
    if (view->closing) {
        poll_closing(view);
        return;
    }
    if (!view->wanted) return;
    expire_target(view, app_airboat_clock_now_ms64());
    if (view->error != ESP_OK || view->gsp_error != ESP_GSP_OK) {
        fail_source(view, view->error);
        return;
    }
    if (view->source == NULL) {
        if (++view->epoch == 0U) ++view->epoch;
        const esp_err_t start = app_follow_source_start(view->epoch, true, &view->source);
        if (start == ESP_ERR_NOT_FINISHED) {
            if (app_airboat_clock_now_ms() - view->opened_ms >= PREVIEW_JOIN_LIMIT_MS)
                view->error = ESP_ERR_TIMEOUT;
            return;
        }
        view->error = start;
        if (view->error != ESP_OK) return;
    }
    bool fresh = false;
    view->error = app_vision_read(view->source, APP_PERSON_FOLLOW_MAX_AGE_MS,
                                  &view->source_snapshot, &fresh);
    if (view->error != ESP_OK) { fail_source(view, view->error); return; }
    if (view->source_snapshot.state == APP_VISION_FAILED ||
        view->source_snapshot.state == APP_VISION_STOPPED ||
        view->source_snapshot.state == APP_VISION_COMPLETED) {
        fail_source(view, view->source_snapshot.last_error);
        return;
    }
    const int64_t now_ms = app_airboat_clock_now_ms64();
    const esp_err_t err = app_vision_acquire_preview(view->source, &view->incoming);
    if (err == ESP_OK) {
        const app_vision_result_t *result = &view->incoming.result;
        for (uint8_t i = 0U; i < result->box_count && i < APP_PERSON_FOLLOW_BOX_CAPACITY; ++i) view->boxes[i] = (app_person_follow_rect_t) {
            result->boxes[i].x1, result->boxes[i].y1, result->boxes[i].x2, result->boxes[i].y2,
        };
        const bool accepted = result->camera_epoch == view->epoch &&
            result->width == APP_VISION_PREVIEW_WIDTH && result->height == APP_VISION_PREVIEW_HEIGHT &&
            result->box_count <= APP_PERSON_FOLLOW_BOX_CAPACITY &&
            app_person_follow_publish(&view->target, result->camera_epoch, result->sequence,
                                      result->acquired_after_us / 1000,
                                      result->width, result->height, view->boxes,
                                      result->box_count, now_ms, APP_PERSON_FOLLOW_MAX_AGE_MS) &&
            app_person_follow_mapping_init(&view->mapping, result->width, result->height,
                (app_person_follow_rect_t) {AIRBOAT_PREVIEW_X, AIRBOAT_PREVIEW_Y,
                 AIRBOAT_PREVIEW_X + AIRBOAT_PREVIEW_WIDTH, AIRBOAT_PREVIEW_Y + AIRBOAT_PREVIEW_HEIGHT});
        if (accepted) {
            if (!release_frame(view, &view->displayed)) {
                fail_source(view, view->error);
                return;
            }
            view->displayed = view->incoming;
            view->incoming.pixels = NULL;
            update_boxes(view);
            if (!view->canvas_active) {
                view->gsp_error = esp_gsp_canvas_set_draw_cb(
                    view->ui, GSP_AIRBOAT_BIND_PREVIEW, draw_preview, view);
                view->canvas_active = view->gsp_error == ESP_GSP_OK;
            } else {
                view->gsp_error = esp_gsp_canvas_invalidate(view->ui, GSP_AIRBOAT_BIND_PREVIEW);
            }
        } else {
            (void)release_frame(view, &view->incoming);
        }
    } else if (err != ESP_ERR_NOT_FOUND) {
        view->error = err;
    }
    if (view->error != ESP_OK || view->gsp_error != ESP_GSP_OK) fail_source(view, view->error);
    else expire_target(view, now_ms);
}

void app_follow_view_select(app_follow_view_handle_t view, int32_t x, int32_t y)
{
    if (view == NULL || !view->wanted || view->closing || view->error != ESP_OK) return;
    expire_target(view, app_airboat_clock_now_ms64());
    if (view->displayed.pixels != NULL) {
        (void)app_person_follow_select(&view->target, &view->mapping, x, y);
    }
    if (view->canvas_active) view->gsp_error = esp_gsp_canvas_invalidate(view->ui, GSP_AIRBOAT_BIND_PREVIEW);
}

const char *app_follow_view_status(app_follow_view_handle_t view)
{
    if (view == NULL) return "正在取景";
    if (view->error == ESP_ERR_NOT_SUPPORTED) return "重新打开相机";
    if (view->error != ESP_OK || view->gsp_error != ESP_GSP_OK) return "重新打开相机";
    if (view->closing) return "正在关闭";
    if (view->target.state == APP_PERSON_FOLLOW_SELECTED) return "已选中";
    if (view->target.state == APP_PERSON_FOLLOW_REACQUIRING) return "正在重新对准";
    if (view->target.state == APP_PERSON_FOLLOW_LOST) return "目标离开 · 点选人物";
    if (view->target.sequence == 0U) return "正在取景";
    return view->target.box_count == 0U ? "请看镜头" : "点选人物";
}

void app_follow_view_read(app_follow_view_handle_t view, app_person_follow_snapshot_t *out)
{
    if (view != NULL && out != NULL) *out = view->target;
}

esp_gsp_err_t app_follow_view_destroy(app_follow_view_handle_t *view)
{
    if (view == NULL) return ESP_GSP_ERR_INVALID_ARG;
    if (*view == NULL) return ESP_GSP_OK;
    app_follow_view_close(*view);
    if ((*view)->source != NULL) {
        poll_closing(*view);
        if ((*view)->source != NULL) return ESP_GSP_ERR_INVALID_STATE;
    }
    if ((*view)->canvas_active) return (*view)->gsp_error;
    free(*view);
    *view = NULL;
    return ESP_GSP_OK;
}
