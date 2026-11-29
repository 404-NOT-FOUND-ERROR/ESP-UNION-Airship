// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "app_flight.h"

#ifdef __cplusplus
extern "C" {
#endif

#define APP_IDLE_PLAY_MIN_WAIT_MS 60000U
#define APP_IDLE_PLAY_MAX_WAIT_MS 120000U
#define APP_IDLE_PLAY_SETTLE_US 1500000U

typedef enum {
    APP_IDLE_PLAY_NONE, APP_IDLE_PLAY_LOOK_LEFT, APP_IDLE_PLAY_LOOK_RIGHT,
    APP_IDLE_PLAY_SWAY, APP_IDLE_PLAY_FACE_RELAXED, APP_IDLE_PLAY_FACE_WINK,
} app_idle_play_choice_t;

/** Caller-owned, single-loop scheduler. No camera, audio, or motor ownership. */
typedef struct {
    uint32_t random, wait_started_ms, wait_ms, count;
    uint64_t stable_since_us, last_settle_us;
    uint32_t flight_epoch;
    app_idle_play_choice_t previous;
    bool waiting, settling;
} app_idle_play_t;

void app_idle_play_init(app_idle_play_t *owner, uint32_t seed);
/** Drop a pending wait. Resuming requires a whole new quiet interval. */
void app_idle_play_interrupt(app_idle_play_t *owner);
/** Before a prepared body's quiet wait, require fresh attitude within 15 deg
 * and all rates <=5 deg/s continuously for 1.5 s. Call each tick, including
 * playing (quiet=false). A failed gate drops the pending wait, never the
 * running clip. BERTH (required=false) remains expression-only. */
bool app_idle_play_settled(app_idle_play_t *owner, bool required, bool quiet,
    const app_flight_snapshot_t *attitude, uint64_t now_us);
/** eligible includes fresh observations, no user takeover, and no interaction.
 * quiet is false while any response (including our own) runs. One choice per
 * completed quiet interval; missed deadlines produce one choice, never a burst. */
app_idle_play_choice_t app_idle_play_tick(app_idle_play_t *owner,
    bool eligible, bool quiet, uint32_t now_ms);
const char *app_idle_play_emote(app_idle_play_choice_t choice);

#ifdef __cplusplus
}
#endif
