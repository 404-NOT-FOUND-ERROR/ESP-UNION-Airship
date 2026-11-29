// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "app_imu.h"
#include "app_response.h"
#include "app_xiaozhi.h"

typedef enum {
    UI_COMFORT_IDLE, UI_COMFORT_DIZZY, UI_COMFORT_OPENING,
    UI_COMFORT_LISTEN, UI_COMFORT_RELIEVED,
} ui_comfort_phase_t;

typedef struct {
    ui_comfort_phase_t phase;
    uint32_t since_ms, generation, opening_turns;
} ui_comfort_t;

/** UI owner: comfort has no body output and owns only the voice round it starts. */
void ui_comfort_tick(ui_comfort_t *s, app_xiaozhi_handle_t session,
    const app_xiaozhi_snapshot_t *chat, const app_xiaozhi_dialogue_t *dialogue,
    bool eligible, bool can_start, app_imu_shake_t shake, uint32_t now);
bool ui_comfort_touch(ui_comfort_t *s, app_xiaozhi_handle_t session, uint32_t now);
app_response_comfort_t ui_comfort_face(const ui_comfort_t *s);
