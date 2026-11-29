// SPDX-License-Identifier: Apache-2.0
#include "ui_comfort.h"
#include <string.h>

#define DIZZY_LIMIT_MS 6500U
#define REPLY_LIMIT_MS 24000U
#define LISTEN_LIMIT_MS 10000U
#define ADMISSION_GRACE_MS 500U
#define RELIEF_MS 1700U

static const uint8_t voice_frames[] = {
#include "comfort_opus.inc"
};
static const app_xiaozhi_prompt_t prompt = {.data = voice_frames, .size = sizeof(voice_frames)};

static bool owns_voice(const ui_comfort_t *s)
{
    return s->phase == UI_COMFORT_OPENING || s->phase == UI_COMFORT_LISTEN;
}

static void stop(ui_comfort_t *s, app_xiaozhi_handle_t session)
{
    if (session && owns_voice(s)) (void)app_xiaozhi_post(session, APP_XIAOZHI_VOICE_CANCEL);
    *s = (ui_comfort_t){0};
}

static void recover(ui_comfort_t *s, app_xiaozhi_handle_t session, uint32_t now)
{
    const uint32_t generation = s->generation;
    stop(s, session);
    s->phase = UI_COMFORT_RELIEVED;
    s->since_ms = now;
    s->generation = generation;
}

static bool reassuring(const char *text)
{
    static const char *const phrases[] = {"我在呢", "我在", "好啦我在", "好啦，我在",
        "好啦我在呢", "好啦，我在呢", "没事了", "没事的", "别怕"};
    for (unsigned i = 0; i < sizeof(phrases) / sizeof(*phrases); ++i) {
        const size_t n = strlen(phrases[i]);
        if (strncmp(text, phrases[i], n) != 0) continue;
        const char *tail = text + n;
        while (*tail == ' ') ++tail;
        if (!*tail || !strcmp(tail, "。") || !strcmp(tail, "！") || !strcmp(tail, "!") ||
            !strcmp(tail, ".")) return true;
    }
    return false;
}

void ui_comfort_tick(ui_comfort_t *s, app_xiaozhi_handle_t session,
    const app_xiaozhi_snapshot_t *chat, const app_xiaozhi_dialogue_t *dialogue,
    bool eligible, bool can_start, app_imu_shake_t shake, uint32_t now)
{
    const bool voice = chat->voice_state >= APP_XIAOZHI_VOICE_PREPARING &&
        chat->voice_state <= APP_XIAOZHI_VOICE_DRAINING;
    if (!eligible) {
        stop(s, session);
        return;
    }
    const uint32_t age = now - s->since_ms;
    switch (s->phase) {
    case UI_COMFORT_IDLE:
        if (!voice && can_start && shake == APP_IMU_SHAKE_MOVING)
            *s = (ui_comfort_t){.phase = UI_COMFORT_DIZZY, .since_ms = now};
        break;
    case UI_COMFORT_DIZZY:
        if (voice || shake == APP_IMU_SHAKE_NONE || age >= DIZZY_LIMIT_MS) {
            *s = (ui_comfort_t){0};
        } else if (shake == APP_IMU_SHAKE_SETTLED && can_start) {
            uint32_t generation = 0U;
            if (session && app_xiaozhi_prompt(session, &prompt, &generation) == APP_XIAOZHI_OK)
                *s = (ui_comfort_t){UI_COMFORT_OPENING, now, generation, chat->completed_turns};
        }
        break;
    case UI_COMFORT_OPENING:
        if (voice && chat->completed_turns != s->opening_turns) {
            if (chat->voice_state == APP_XIAOZHI_VOICE_LISTENING) {
                s->phase = UI_COMFORT_LISTEN;
                s->since_ms = now;
                s->generation = chat->voice_generation;
            }
        } else if (voice && chat->voice_generation != s->generation && age > ADMISSION_GRACE_MS) {
            *s = (ui_comfort_t){0};
        }
        if ((!voice && age > ADMISSION_GRACE_MS) || age >= REPLY_LIMIT_MS)
            recover(s, session, now);
        break;
    case UI_COMFORT_LISTEN:
        if (!voice || chat->voice_generation != s->generation) {
            *s = (ui_comfort_t){0};
        } else if (dialogue->generation == s->generation && dialogue->user[0]) {
            if (reassuring(dialogue->user)) recover(s, session, now);
            else *s = (ui_comfort_t){0}; /* Other words continue as normal chat. */
        } else if (age >= LISTEN_LIMIT_MS) {
            recover(s, session, now);
        }
        break;
    case UI_COMFORT_RELIEVED:
        if ((voice && chat->voice_generation != s->generation) || age >= RELIEF_MS)
            *s = (ui_comfort_t){0};
        break;
    }
}

bool ui_comfort_touch(ui_comfort_t *s, app_xiaozhi_handle_t session, uint32_t now)
{
    if (s->phase == UI_COMFORT_IDLE || s->phase == UI_COMFORT_RELIEVED) return false;
    recover(s, session, now);
    return true;
}

app_response_comfort_t ui_comfort_face(const ui_comfort_t *s)
{
    if (s->phase == UI_COMFORT_DIZZY) return APP_RESPONSE_COMFORT_DIZZY;
    if (s->phase == UI_COMFORT_RELIEVED) return APP_RESPONSE_COMFORT_RELIEVED;
    return APP_RESPONSE_COMFORT_NONE;
}
