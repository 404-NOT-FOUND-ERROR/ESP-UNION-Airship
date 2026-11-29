// SPDX-License-Identifier: Apache-2.0
#include "app_idle_play.h"
#include <string.h>
#include <math.h>

#define SETTLE_MAX_AGE_US 100000U
#define SETTLE_MAX_TILT_DEG 15.0f
#define SETTLE_MAX_RATE_DPS 5.0f

static uint32_t next_random(app_idle_play_t *s)
{
    s->random ^= s->random << 13;
    s->random ^= s->random >> 17;
    s->random ^= s->random << 5;
    return s->random;
}

void app_idle_play_init(app_idle_play_t *s, uint32_t seed)
{
    if (!s) return;
    memset(s, 0, sizeof(*s));
    s->random = seed ? seed : 0x9e3779b9U;
}

void app_idle_play_interrupt(app_idle_play_t *s)
{
    if (s) s->waiting = false;
}

bool app_idle_play_settled(app_idle_play_t *s, bool required, bool quiet,
    const app_flight_snapshot_t *a, uint64_t now_us)
{
    if (!s) return false;
    if (!required) { s->settling = false; return true; }
    bool stable = quiet && a && a->valid && a->heading_valid &&
        a->state == APP_FLIGHT_READY && a->epoch && a->timestamp_us <= now_us &&
        now_us - a->timestamp_us < SETTLE_MAX_AGE_US &&
        isfinite(a->roll_deg) && fabsf(a->roll_deg) <= SETTLE_MAX_TILT_DEG &&
        isfinite(a->pitch_deg) && fabsf(a->pitch_deg) <= SETTLE_MAX_TILT_DEG &&
        isfinite(a->yaw_rate_dps) && fabsf(a->yaw_rate_dps) <= SETTLE_MAX_RATE_DPS;
    for (unsigned axis = 0; stable && axis < 3; ++axis)
        stable = isfinite(a->gyro_body_dps[axis]) &&
            fabsf(a->gyro_body_dps[axis]) <= SETTLE_MAX_RATE_DPS;
    if (!stable || (s->settling && now_us < s->last_settle_us)) {
        s->settling = false;
        app_idle_play_interrupt(s);
        return false;
    }
    if (!s->settling || s->flight_epoch != a->epoch ||
        now_us - s->last_settle_us >= SETTLE_MAX_AGE_US) {
        s->stable_since_us = now_us;
        s->flight_epoch = a->epoch;
        s->settling = true;
        app_idle_play_interrupt(s);
    }
    s->last_settle_us = now_us;
    return now_us - s->stable_since_us >= APP_IDLE_PLAY_SETTLE_US;
}

app_idle_play_choice_t app_idle_play_tick(app_idle_play_t *s,
    bool eligible, bool quiet, uint32_t now_ms)
{
    if (!s) return APP_IDLE_PLAY_NONE;
    if (!eligible || !quiet) {
        app_idle_play_interrupt(s);
        return APP_IDLE_PLAY_NONE;
    }
    if (!s->waiting) {
        s->wait_ms = APP_IDLE_PLAY_MIN_WAIT_MS + next_random(s) %
            (APP_IDLE_PLAY_MAX_WAIT_MS - APP_IDLE_PLAY_MIN_WAIT_MS + 1U);
        s->wait_started_ms = now_ms;
        s->waiting = true;
        return APP_IDLE_PLAY_NONE;
    }
    const uint32_t elapsed = now_ms - s->wait_started_ms;
    if (elapsed >= UINT32_C(0x80000000)) {
        app_idle_play_interrupt(s);
        return APP_IDLE_PLAY_NONE;
    }
    if (elapsed < s->wait_ms) return APP_IDLE_PLAY_NONE;
    const uint32_t roll = next_random(s);
    app_idle_play_choice_t choice = s->previous == APP_IDLE_PLAY_NONE ?
        (app_idle_play_choice_t)(1U + roll % 5U) :
        (app_idle_play_choice_t)(1U + ((uint32_t)s->previous + roll % 4U) % 5U);
    s->previous = choice;
    s->waiting = false;
    ++s->count;
    return choice;
}

const char *app_idle_play_emote(app_idle_play_choice_t choice)
{
    switch (choice) {
    case APP_IDLE_PLAY_LOOK_LEFT: return "look_left";
    case APP_IDLE_PLAY_LOOK_RIGHT: return "look_right";
    case APP_IDLE_PLAY_SWAY: return "beat_swing";
    case APP_IDLE_PLAY_FACE_RELAXED: return "relaxed";
    case APP_IDLE_PLAY_FACE_WINK: return "winking";
    default: return NULL;
    }
}
