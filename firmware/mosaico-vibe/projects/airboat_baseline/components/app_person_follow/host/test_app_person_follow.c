// SPDX-License-Identifier: Apache-2.0
#include <assert.h>
#include <stdio.h>

#include "app_person_follow.h"

static app_person_follow_rect_t box(int x1, int y1, int x2, int y2)
{
    return (app_person_follow_rect_t) {x1, y1, x2, y2};
}

static void test_mapping_and_hit_test(void)
{
    app_person_follow_mapping_t mapping;
    assert(app_person_follow_mapping_init(&mapping, 720U, 1280U,
                                          box(24, 40, 456, 328)));
    app_person_follow_rect_t display;
    assert(app_person_follow_map_box(&mapping, box(180, 320, 420, 860), &display));
    assert(display.x1 >= 24 && display.x2 <= 456);
    assert(display.y1 >= 40 && display.y2 <= 328);
    assert(app_person_follow_hit_test(&mapping, box(180, 320, 420, 860),
                                      (display.x1 + display.x2) / 2,
                                      (display.y1 + display.y2) / 2));
    assert(!app_person_follow_hit_test(&mapping, box(180, 320, 420, 860), 25, 41));
    puts("person follow: shared letterbox mapping and inverse hit test passed");
}

static void test_select_and_continuity(void)
{
    const app_person_follow_rect_t first[] = {box(100, 180, 260, 620), box(430, 190, 560, 600)};
    const app_person_follow_rect_t next[] = {box(115, 190, 275, 630), box(430, 190, 560, 600)};
    app_person_follow_snapshot_t snapshot;
    app_person_follow_init(&snapshot);
    assert(app_person_follow_publish(&snapshot, 1U, 1U, 1000, 720U, 1280U,
                                     first, 2U, 1100, 600U));
    app_person_follow_mapping_t mapping;
    assert(app_person_follow_mapping_init(&mapping, 720U, 1280U, box(0, 0, 432, 288)));
    app_person_follow_rect_t mapped;
    assert(app_person_follow_map_box(&mapping, first[0], &mapped));
    assert(app_person_follow_select(&snapshot, &mapping,
                                    (mapped.x1 + mapped.x2) / 2,
                                    (mapped.y1 + mapped.y2) / 2));
    assert(snapshot.state == APP_PERSON_FOLLOW_SELECTED && snapshot.selected_index == 0);
    assert(app_person_follow_publish(&snapshot, 1U, 2U, 1200, 720U, 1280U,
                                     next, 2U, 1300, 600U));
    assert(snapshot.state == APP_PERSON_FOLLOW_SELECTED && snapshot.selected_index == 0);
    assert(app_person_follow_publish(&snapshot, 2U, 1U, 1400, 720U, 1280U,
                                     next, 2U, 1500, 600U));
    assert(snapshot.state == APP_PERSON_FOLLOW_READY && snapshot.selected_index < 0);
    assert(!app_person_follow_publish(&snapshot, 2U, 2U, 1000, 720U, 1280U,
                                      next, 2U, 1800, 600U));
    assert(snapshot.sequence == 1U && snapshot.box_count == 2U);
    assert(app_person_follow_tick(&snapshot, 2001, 600U));
    assert(snapshot.state == APP_PERSON_FOLLOW_LOST && snapshot.box_count == 0U);
    puts("person follow: touch selection, continuity and stale reset passed");
}

static void test_switch_ambiguity_and_loss(void)
{
    app_person_follow_snapshot_t snapshot;
    app_person_follow_mapping_t mapping;
    const app_person_follow_rect_t people[] = {box(100, 100, 250, 500), box(400, 100, 550, 500)};
    const app_person_follow_rect_t ambiguous[] = {box(400, 100, 540, 500), box(410, 100, 550, 500)};
    app_person_follow_init(&snapshot);
    assert(app_person_follow_mapping_init(&mapping, 720U, 1280U, box(0, 0, 180, 320)));
    assert(app_person_follow_publish(&snapshot, 1U, 1U, 1000, 720U, 1280U, people, 2U, 1100, 600U));
    assert(app_person_follow_select(&snapshot, &mapping, 40, 70));
    assert(snapshot.selected_index == 0);
    assert(app_person_follow_select(&snapshot, &mapping, 115, 70));
    assert(snapshot.selected_index == 1);
    assert(app_person_follow_publish(&snapshot, 1U, 2U, 1200, 720U, 1280U, ambiguous, 2U, 1300, 600U));
    assert(snapshot.state == APP_PERSON_FOLLOW_LOST && snapshot.selected_index < 0);
    assert(!app_person_follow_select(&snapshot, &mapping, 115, 70));
    assert(app_person_follow_publish(&snapshot, 1U, 3U, 1400, 720U, 1280U, people, 2U, 1500, 600U));
    assert(snapshot.state == APP_PERSON_FOLLOW_LOST && snapshot.selected_index < 0);
    assert(app_person_follow_select(&snapshot, &mapping, 40, 70));
    assert(app_person_follow_publish(&snapshot, 1U, 4U, 1600, 720U, 1280U, NULL, 0U, 1700, 600U));
    assert(snapshot.state == APP_PERSON_FOLLOW_REACQUIRING && snapshot.selected_index < 0);
    app_person_follow_reset(&snapshot);
    assert(snapshot.state == APP_PERSON_FOLLOW_IDLE && snapshot.sequence == 0U);
    puts("person follow: explicit switching, ambiguity, occlusion and reset passed");
}

static void select_person(app_person_follow_snapshot_t *snapshot, int64_t acquired_ms)
{
    const app_person_follow_rect_t person = {100, 100, 250, 500};
    app_person_follow_mapping_t mapping;
    app_person_follow_init(snapshot);
    assert(app_person_follow_mapping_init(&mapping, 720U, 1280U, box(0, 0, 180, 320)));
    assert(app_person_follow_publish(snapshot, 1U, 1U, acquired_ms, 720U, 1280U,
                                     &person, 1U, acquired_ms + 30, 600U));
    assert(app_person_follow_select(snapshot, &mapping, 40, 70));
}

static void test_short_detection_gaps(void)
{
    app_person_follow_snapshot_t snapshot;
    select_person(&snapshot, 1000);
    const app_person_follow_rect_t shifted = {125, 105, 275, 505};
    for (uint32_t seq = 2U; seq <= 4U; ++seq) {
        const int64_t acquired = 1000 + (int64_t)(seq - 1U) * 150;
        assert(app_person_follow_publish(&snapshot, 1U, seq, acquired, 720U, 1280U,
                                         NULL, 0U, acquired + 30, 600U));
        assert(snapshot.state == APP_PERSON_FOLLOW_REACQUIRING);
        assert(snapshot.selected_index == -1 && snapshot.box_count == 0U);
        assert(snapshot.last_selected_ms == 1000);
    }
    assert(app_person_follow_publish(&snapshot, 1U, 5U, 1600, 720U, 1280U,
                                     &shifted, 1U, 1630, 600U));
    assert(snapshot.state == APP_PERSON_FOLLOW_SELECTED && snapshot.selected_index == 0);
    assert(snapshot.last_selected_ms == 1600);
    assert(app_person_follow_publish(&snapshot, 1U, 6U, 1750, 720U, 1280U,
                                     NULL, 0U, 1780, 600U));
    assert(snapshot.state == APP_PERSON_FOLLOW_REACQUIRING);
    assert(!app_person_follow_tick(&snapshot, 2300, 600U));
    assert(snapshot.last_selected_ms == 1600);
    puts("person follow: three missed frames recover the same target; misses never renew it");
}

static void test_reacquisition_deadline(void)
{
    app_person_follow_snapshot_t snapshot;
    const app_person_follow_rect_t person = {100, 100, 250, 500};
    select_person(&snapshot, 1000);
    assert(app_person_follow_publish(&snapshot, 1U, 2U, 1600, 720U, 1280U,
                                     NULL, 0U, 1600, 600U));
    assert(!app_person_follow_tick(&snapshot, 1800, 600U));
    assert(snapshot.state == APP_PERSON_FOLLOW_REACQUIRING);
    assert(app_person_follow_tick(&snapshot, 1801, 600U));
    assert(snapshot.state == APP_PERSON_FOLLOW_LOST && snapshot.last_selected_ms == -1);
    assert(app_person_follow_publish(&snapshot, 1U, 3U, 1850, 720U, 1280U,
                                     &person, 1U, 1880, 600U));
    assert(snapshot.state == APP_PERSON_FOLLOW_LOST && snapshot.selected_index == -1);
    select_person(&snapshot, 1000);
    assert(app_person_follow_publish(&snapshot, 1U, 2U, 1750, 720U, 1280U,
                                     &person, 1U, 1800, 600U));
    assert(snapshot.state == APP_PERSON_FOLLOW_SELECTED);
    select_person(&snapshot, 1000);
    assert(app_person_follow_publish(&snapshot, 1U, 2U, 1750, 720U, 1280U,
                                     &person, 1U, 1801, 600U));
    assert(snapshot.state == APP_PERSON_FOLLOW_LOST);
    puts("person follow: 800ms deadline uses last confirmed capture and cannot revive old selection");
}

static void test_frame_expiry_is_separate(void)
{
    app_person_follow_snapshot_t snapshot;
    const app_person_follow_rect_t person = {105, 100, 255, 500};
    select_person(&snapshot, 1000);
    assert(!app_person_follow_tick(&snapshot, 1600, 600U));
    assert(app_person_follow_tick(&snapshot, 1601, 600U));
    assert(snapshot.state == APP_PERSON_FOLLOW_REACQUIRING);
    assert(snapshot.selected_index == -1 && snapshot.box_count == 0U);
    assert(app_person_follow_publish(&snapshot, 1U, 2U, 1670, 720U, 1280U,
                                     &person, 1U, 1700, 600U));
    assert(snapshot.state == APP_PERSON_FOLLOW_SELECTED);
    assert(app_person_follow_tick(&snapshot, 2471, 600U));
    assert(snapshot.state == APP_PERSON_FOLLOW_LOST && snapshot.selected_index == -1);
    puts("person follow: stale displayed boxes are removed while a short matching anchor survives");
}

static void test_gap_ambiguity_and_other_person(void)
{
    app_person_follow_snapshot_t snapshot;
    const app_person_follow_rect_t other = {400, 100, 550, 500};
    const app_person_follow_rect_t ambiguous[] = {{105, 100, 255, 500}, {120, 100, 270, 500}};
    const app_person_follow_rect_t person = {100, 100, 250, 500};
    select_person(&snapshot, 1000);
    assert(app_person_follow_publish(&snapshot, 1U, 2U, 1150, 720U, 1280U,
                                     &other, 1U, 1180, 600U));
    assert(snapshot.state == APP_PERSON_FOLLOW_REACQUIRING && snapshot.selected_index == -1);
    assert(app_person_follow_publish(&snapshot, 1U, 3U, 1300, 720U, 1280U,
                                     ambiguous, 2U, 1330, 600U));
    assert(snapshot.state == APP_PERSON_FOLLOW_LOST && snapshot.last_selected_ms == -1);
    assert(app_person_follow_publish(&snapshot, 1U, 4U, 1450, 720U, 1280U,
                                     &person, 1U, 1480, 600U));
    assert(snapshot.state == APP_PERSON_FOLLOW_LOST && snapshot.selected_index == -1);
    puts("person follow: unrelated boxes never replace selection; ambiguous return requires a tap");
}

static void test_gap_generation_order_reset(void)
{
    app_person_follow_snapshot_t snapshot;
    const app_person_follow_rect_t person = {100, 100, 250, 500};
    select_person(&snapshot, 1000);
    assert(app_person_follow_publish(&snapshot, 1U, 2U, 1150, 720U, 1280U,
                                     NULL, 0U, 1180, 600U));
    assert(!app_person_follow_publish(&snapshot, 1U, 1U, 1100, 720U, 1280U,
                                      &person, 1U, 1330, 600U));
    assert(snapshot.state == APP_PERSON_FOLLOW_REACQUIRING && snapshot.last_selected_ms == 1000);
    assert(app_person_follow_publish(&snapshot, 2U, 1U, 1300, 720U, 1280U,
                                     &person, 1U, 1330, 600U));
    assert(snapshot.state == APP_PERSON_FOLLOW_READY && snapshot.last_selected_ms == -1);
    select_person(&snapshot, 2000);
    assert(app_person_follow_publish(&snapshot, 1U, 2U, 2150, 720U, 1280U,
                                     NULL, 0U, 2180, 600U));
    app_person_follow_reset(&snapshot);
    assert(snapshot.state == APP_PERSON_FOLLOW_IDLE && snapshot.last_selected_ms == -1);
    assert(app_person_follow_publish(&snapshot, 3U, 1U, 2300, 720U, 1280U,
                                     &person, 1U, 2330, 600U));
    assert(snapshot.state == APP_PERSON_FOLLOW_READY && snapshot.selected_index == -1);
    puts("person follow: delayed frames, camera generations and close/reopen never revive anchors");
}

static void test_input_age_and_order(void)
{
    app_person_follow_snapshot_t snapshot;
    app_person_follow_mapping_t mapping;
    const app_person_follow_rect_t people[] = {box(100, 100, 250, 500)};
    app_person_follow_init(&snapshot);
    assert(app_person_follow_publish(&snapshot, 1U, UINT32_MAX, 1000, 720U, 1280U, people, 1U, 1100, 600U));
    assert(!app_person_follow_publish(&snapshot, 1U, UINT32_MAX, 1100, 720U, 1280U, people, 1U, 1200, 600U));
    assert(!app_person_follow_publish(&snapshot, 1U, 1U, 999, 720U, 1280U, people, 1U, 1200, 600U));
    assert(app_person_follow_publish(&snapshot, 1U, 1U, 1200, 720U, 1280U, people, 1U, 1300, 600U));
    assert(!app_person_follow_publish(&snapshot, 1U, 2U, 1400, 720U, 1280U, people, 1U, 1300, 600U));
    assert(app_person_follow_mapping_init(&mapping, 360U, 640U, box(0, 0, 180, 320)));
    assert(!app_person_follow_select(&snapshot, &mapping, 40, 70));
    assert(app_person_follow_mapping_init(&mapping, 720U, 1280U, box(0, 0, 180, 320)));
    assert(app_person_follow_select(&snapshot, &mapping, 40, 70));
    assert(!app_person_follow_tick(&snapshot, 1800, 600U));
    assert(app_person_follow_tick(&snapshot, 1801, 600U));
    assert(!app_person_follow_select(&snapshot, &mapping, 40, 70));
    assert(!app_person_follow_publish(&snapshot, 1U, 2U, 2000, 10U, 10U, people, 1U, 2000, 600U));
    assert(!app_person_follow_mapping_init(&mapping, 0U, 640U, box(0, 0, 180, 320)));
    assert(!app_person_follow_mapping_init(&mapping, 720U, 1280U, box(0, 0, 0, 320)));
    puts("person follow: duplicate/order/wrap, age boundary and invalid geometry passed");
}

int main(void)
{
    test_mapping_and_hit_test();
    test_select_and_continuity();
    test_switch_ambiguity_and_loss();
    test_input_age_and_order();
    test_short_detection_gaps();
    test_reacquisition_deadline();
    test_frame_expiry_is_separate();
    test_gap_ambiguity_and_other_person();
    test_gap_generation_order_reset();
    puts("app_person_follow: 9 test groups passed");
    return 0;
}
