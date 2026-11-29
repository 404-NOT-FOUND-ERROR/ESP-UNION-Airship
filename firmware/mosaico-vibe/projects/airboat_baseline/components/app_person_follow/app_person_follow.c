// SPDX-License-Identifier: Apache-2.0
#include "app_person_follow.h"

#include <stddef.h>

#define MAX_DIMENSION 32768U
#define MATCH_IOU_PERMILLE 300
#define AMBIGUOUS_IOU_PERMILLE 150

static bool valid_rect(app_person_follow_rect_t rect)
{
    return rect.x1 >= 0 && rect.y1 >= 0 && rect.x2 > rect.x1 && rect.y2 > rect.y1 &&
           rect.x2 <= (int32_t)MAX_DIMENSION && rect.y2 <= (int32_t)MAX_DIMENSION;
}

bool app_person_follow_mapping_init(app_person_follow_mapping_t *mapping,
                                    uint32_t width, uint32_t height,
                                    app_person_follow_rect_t viewport)
{
    if (mapping == NULL || width == 0U || height == 0U ||
        width > MAX_DIMENSION || height > MAX_DIMENSION || !valid_rect(viewport)) return false;
    const int32_t view_w = viewport.x2 - viewport.x1;
    const int32_t view_h = viewport.y2 - viewport.y1;
    const bool fit_width = (int64_t)view_w * height <= (int64_t)view_h * width;
    const int32_t numerator = fit_width ? view_w : view_h;
    const int32_t denominator = (int32_t)(fit_width ? width : height);
    const int32_t drawn_w = (int32_t)((int64_t)width * numerator / denominator);
    const int32_t drawn_h = (int32_t)((int64_t)height * numerator / denominator);
    if (drawn_w == 0 || drawn_h == 0) return false;
    *mapping = (app_person_follow_mapping_t) {
        .source = {0, 0, (int32_t)width, (int32_t)height}, .viewport = viewport,
        .offset_x = viewport.x1 + (view_w - drawn_w) / 2,
        .offset_y = viewport.y1 + (view_h - drawn_h) / 2,
        .scale_num = numerator, .scale_den = denominator,
    };
    return true;
}

bool app_person_follow_map_box(const app_person_follow_mapping_t *mapping,
                               app_person_follow_rect_t source,
                               app_person_follow_rect_t *out_display)
{
    if (mapping == NULL || out_display == NULL || mapping->scale_num <= 0 ||
        mapping->scale_den <= 0 || !valid_rect(mapping->source) ||
        !valid_rect(source) || source.x2 > mapping->source.x2 ||
        source.y2 > mapping->source.y2) return false;
    const int32_t n = mapping->scale_num;
    const int32_t d = mapping->scale_den;
    *out_display = (app_person_follow_rect_t) {
        mapping->offset_x + (int32_t)((int64_t)source.x1 * n / d),
        mapping->offset_y + (int32_t)((int64_t)source.y1 * n / d),
        mapping->offset_x + (int32_t)((int64_t)source.x2 * n / d),
        mapping->offset_y + (int32_t)((int64_t)source.y2 * n / d),
    };
    return out_display->x2 > out_display->x1 && out_display->y2 > out_display->y1;
}

bool app_person_follow_hit_test(const app_person_follow_mapping_t *mapping,
                                app_person_follow_rect_t source, int32_t x, int32_t y)
{
    app_person_follow_rect_t display;
    return app_person_follow_map_box(mapping, source, &display) &&
           x >= display.x1 && x < display.x2 && y >= display.y1 && y < display.y2;
}

void app_person_follow_init(app_person_follow_snapshot_t *snapshot)
{
    if (snapshot != NULL) *snapshot = (app_person_follow_snapshot_t) {
        .state = APP_PERSON_FOLLOW_IDLE, .selected_index = -1,
        .last_selected_ms = -1,
    };
}

static int64_t overlap_score(app_person_follow_rect_t a, app_person_follow_rect_t b)
{
    const int32_t x1 = a.x1 > b.x1 ? a.x1 : b.x1;
    const int32_t y1 = a.y1 > b.y1 ? a.y1 : b.y1;
    const int32_t x2 = a.x2 < b.x2 ? a.x2 : b.x2;
    const int32_t y2 = a.y2 < b.y2 ? a.y2 : b.y2;
    const int64_t intersection = x2 > x1 && y2 > y1 ? (int64_t)(x2 - x1) * (y2 - y1) : 0;
    const int64_t area = (int64_t)(a.x2 - a.x1) * (a.y2 - a.y1) +
                         (int64_t)(b.x2 - b.x1) * (b.y2 - b.y1) - intersection;
    return area > 0 ? intersection * 1000 / area : 0;
}

static bool is_fresh(int64_t acquired, int64_t now, uint32_t max_age_ms)
{
    return acquired >= 0 && now >= acquired && max_age_ms != 0U &&
           now - acquired <= max_age_ms;
}

static bool has_anchor(const app_person_follow_snapshot_t *snapshot)
{
    return snapshot->state == APP_PERSON_FOLLOW_SELECTED ||
           snapshot->state == APP_PERSON_FOLLOW_REACQUIRING;
}

static void clear_anchor(app_person_follow_snapshot_t *snapshot)
{
    snapshot->last_selected_box = (app_person_follow_rect_t) {0};
    snapshot->last_selected_ms = -1;
    snapshot->selected_index = -1;
}

static void confirm_target(app_person_follow_snapshot_t *snapshot, int8_t index)
{
    snapshot->selected_index = index;
    snapshot->last_selected_box = snapshot->boxes[index].box;
    snapshot->last_selected_ms = snapshot->acquired_after_ms;
    snapshot->state = APP_PERSON_FOLLOW_SELECTED;
}

bool app_person_follow_tick(app_person_follow_snapshot_t *snapshot,
                            int64_t now_ms, uint32_t max_age_ms)
{
    if (snapshot == NULL || snapshot->sequence == 0U) return false;
    const app_person_follow_state_t old_state = snapshot->state;
    const uint8_t old_count = snapshot->box_count;
    const int8_t old_selected = snapshot->selected_index;
    const bool expired = !is_fresh(snapshot->acquired_after_ms, now_ms, max_age_ms);
    const uint32_t reacquire_ms=snapshot->reacquire_ms && snapshot->reacquire_ms<=1500U ?
        snapshot->reacquire_ms : APP_PERSON_FOLLOW_REACQUIRE_MS;
    if (has_anchor(snapshot) &&
        !is_fresh(snapshot->last_selected_ms, now_ms, reacquire_ms)) {
        clear_anchor(snapshot);
        snapshot->state = APP_PERSON_FOLLOW_LOST;
    } else if (expired) {
        snapshot->selected_index = -1;
        snapshot->state = has_anchor(snapshot) ? APP_PERSON_FOLLOW_REACQUIRING :
                          APP_PERSON_FOLLOW_LOST;
    }
    if (expired) snapshot->box_count = 0U;
    return old_state != snapshot->state || old_count != snapshot->box_count ||
           old_selected != snapshot->selected_index;
}

bool app_person_follow_publish(app_person_follow_snapshot_t *snapshot,
                               uint32_t epoch, uint32_t sequence, int64_t acquired_ms,
                               uint32_t width, uint32_t height,
                               const app_person_follow_rect_t *boxes, uint8_t count,
                               int64_t now_ms, uint32_t max_age_ms)
{
    if (snapshot == NULL || epoch == 0U || sequence == 0U || width == 0U || height == 0U ||
        width > MAX_DIMENSION || height > MAX_DIMENSION ||
        (count != 0U && boxes == NULL) || count > APP_PERSON_FOLLOW_BOX_CAPACITY) return false;
    (void)app_person_follow_tick(snapshot, now_ms, max_age_ms);
    if (!is_fresh(acquired_ms, now_ms, max_age_ms)) return false;
    if (epoch == snapshot->camera_epoch && snapshot->sequence != 0U &&
        ((int32_t)(sequence - snapshot->sequence) <= 0 ||
         acquired_ms < snapshot->acquired_after_ms)) return false;
    for (uint8_t i = 0U; i < count; ++i) {
        if (!valid_rect(boxes[i]) || boxes[i].x2 > (int32_t)width ||
            boxes[i].y2 > (int32_t)height) return false;
    }
    const bool was_tracking = has_anchor(snapshot);
    const bool was_lost = snapshot->state == APP_PERSON_FOLLOW_LOST;
    const bool same_camera = epoch == snapshot->camera_epoch && width == snapshot->frame_width &&
                             height == snapshot->frame_height;
    int8_t match = -1;
    unsigned candidates = 0U;
    if (was_tracking && same_camera) {
        const app_person_follow_rect_t old = snapshot->last_selected_box;
        for (uint8_t i = 0U; i < count; ++i) {
            const int64_t score = overlap_score(old, boxes[i]);
            if (score >= AMBIGUOUS_IOU_PERMILLE) ++candidates;
            if (score >= MATCH_IOU_PERMILLE) match = (int8_t)i;
        }
        if (candidates != 1U) match = -1;
    }
    snapshot->camera_epoch = epoch;
    snapshot->sequence = sequence;
    snapshot->acquired_after_ms = acquired_ms;
    snapshot->frame_width = width;
    snapshot->frame_height = height;
    snapshot->box_count = count;
    snapshot->selected_index = match;
    for (uint8_t i = 0U; i < count; ++i) snapshot->boxes[i] = (app_person_follow_candidate_t) {
        .box = boxes[i], .sequence = sequence, .camera_epoch = epoch,
        .acquired_after_ms = acquired_ms,
    };
    if (match >= 0) {
        confirm_target(snapshot, match);
    } else if (was_tracking && same_camera && candidates <= 1U) {
        // Empty results cannot renew the deadline. Only a fresh, unique match can.
        snapshot->state = APP_PERSON_FOLLOW_REACQUIRING;
    } else {
        clear_anchor(snapshot);
        snapshot->state = (was_tracking || was_lost) && same_camera ?
                          APP_PERSON_FOLLOW_LOST : APP_PERSON_FOLLOW_READY;
    }
    return true;
}

bool app_person_follow_select(app_person_follow_snapshot_t *snapshot,
                              const app_person_follow_mapping_t *mapping, int32_t x, int32_t y)
{
    if (snapshot == NULL || mapping == NULL || snapshot->sequence == 0U ||
        mapping->source.x2 != (int32_t)snapshot->frame_width ||
        mapping->source.y2 != (int32_t)snapshot->frame_height) return false;
    int8_t found = -1;
    for (uint8_t i = 0U; i < snapshot->box_count; ++i) {
        if (!app_person_follow_hit_test(mapping, snapshot->boxes[i].box, x, y)) continue;
        if (found >= 0) {
            clear_anchor(snapshot);
            snapshot->state = APP_PERSON_FOLLOW_LOST;
            return false;
        }
        found = (int8_t)i;
    }
    if (found < 0) return false;
    confirm_target(snapshot, found);
    return true;
}

void app_person_follow_reset(app_person_follow_snapshot_t *snapshot)
{
    app_person_follow_init(snapshot);
}
