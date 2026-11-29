// SPDX-License-Identifier: Apache-2.0
#include "ui_presence.h"

/* Full-frame S31 results arrive about every 700 ms and include about 1400 ms
 * of capture/inference age. Keep that stream continuous, but expire a stopped
 * camera. This bound is only for social presence, not motor or IMU deadlines. */
#define FRAME_FRESH_MS 2500U
#define EMPTY_HOLD_MS 900U
#define PERSON_HOLD_MS 400U
#define RETRY_MS 15000U
#define REACTION_PAUSE_MS 750U
#define REACTION_LIMIT_MS 1600U
#define VOICE_LIMIT_MS 15000U
#define VOICE_START_MS 1200U

static const uint8_t prompt_data[] = {
#include "spotted_opus.inc"
};
static const app_xiaozhi_prompt_t prompt = {
    .data = prompt_data, .size = sizeof(prompt_data), .one_shot = true,
};

const app_xiaozhi_prompt_t *ui_presence_prompt(void) { return &prompt; }

static void unknown(ui_presence_t *s)
{
    s->visible = UI_PRESENCE_UNKNOWN;
    s->armed = s->pending = false;
    s->samples = 0;
}

static void observe(ui_presence_t *s)
{
    const app_vision_result_t *frame = &s->frame.latest;
    if (s->sequence == frame->sequence) return;
    s->sequence = frame->sequence;
    const uint32_t sampled_at = (uint32_t)(frame->acquired_after_us / 1000);
    if (s->samples && sampled_at - s->last_sample > FRAME_FRESH_MS) unknown(s);
    s->last_sample = sampled_at;
    const bool person = frame->box_count != 0U;
    if (!s->samples || person != s->sample_person) {
        s->sample_person = person;
        s->sample_since = sampled_at;
        s->samples = 1U;
    } else if (s->samples < UINT8_MAX) ++s->samples;
    if (person && s->samples >= 3U && sampled_at - s->sample_since >= PERSON_HOLD_MS) {
        s->visible = UI_PRESENCE_PERSON;
    } else if (!person && s->samples >= 4U && sampled_at - s->sample_since >= EMPTY_HOLD_MS) {
        s->visible = UI_PRESENCE_EMPTY;
        s->armed = true;
        s->pending = false;
    }
}

void ui_presence_poll(ui_presence_t *s, bool wanted, uint32_t now)
{
    s->enabled = wanted;
    if (!wanted && s->camera) s->closing = true;
    if (s->closing) {
        if (app_vision_stop(s->camera, 0U) == ESP_OK && app_vision_destroy(&s->camera) == ESP_OK)
            s->closing = false;
        unknown(s);
        return;
    }
    if (!wanted) { unknown(s); return; }
    if (!s->camera) {
        if (s->unsupported || (s->retry && (int32_t)(now - s->retry_at) < 0)) return;
        if (++s->epoch == 0U) ++s->epoch;
        const esp_err_t err = app_follow_source_start(s->epoch, false, &s->camera);
        s->unsupported = err == ESP_ERR_NOT_SUPPORTED;
        s->retry = err != ESP_OK;
        s->retry_at = now + (err == ESP_ERR_NOT_FINISHED ? 300U : RETRY_MS);
        s->sequence = 0;
        return;
    }
    bool fresh = false;
    const esp_err_t err = app_vision_read(s->camera, FRAME_FRESH_MS, &s->frame, &fresh);
    if (err != ESP_OK || s->frame.state >= APP_VISION_COMPLETED) {
        s->closing = s->retry = true;
        s->retry_at = now + RETRY_MS;
        unknown(s);
    } else if (!fresh || s->frame.latest.camera_epoch != s->epoch) {
        unknown(s);
    } else {
        observe(s);
    }
}

bool ui_presence_spotted(ui_presence_t *s, uint32_t now)
{
    if (!s->armed || s->visible != UI_PRESENCE_PERSON) return false;
    s->armed = false;
    if (s->reaction_count && now - s->reaction_at < 20000U) return false;
    s->pending = true;
    s->reaction_at = now;
    ++s->reaction_count;
    return true;
}

bool ui_presence_voice_due(ui_presence_t *s, bool allowed, uint32_t now)
{
    if (!s->pending) return false;
    const uint32_t age = now - s->reaction_at;
    if (age >= REACTION_LIMIT_MS || !allowed || !s->sample_person) {
        s->pending = false;
        return false;
    }
    if (age < REACTION_PAUSE_MS) return false;
    s->pending = false;
    return true;
}

void ui_presence_voice_started(ui_presence_t *s, uint32_t generation, uint32_t now)
{
    s->voice_generation = generation;
    s->voice_at = now;
    s->speaking = true;
    s->stop_sent = false;
}

void ui_presence_voice_tick(ui_presence_t *s, app_xiaozhi_handle_t session,
    const app_xiaozhi_snapshot_t *chat, bool allowed, uint32_t now)
{
    if (!s->speaking) return;
    const bool active = chat->voice_state >= APP_XIAOZHI_VOICE_PREPARING &&
        chat->voice_state <= APP_XIAOZHI_VOICE_DRAINING;
    const uint32_t age = now - s->voice_at;
    if (chat->voice_generation != s->voice_generation) {
        if (active || age >= VOICE_START_MS || s->stop_sent) s->speaking = false;
        else if (!allowed && app_xiaozhi_post(session, APP_XIAOZHI_VOICE_CANCEL) == APP_XIAOZHI_OK)
            s->speaking = s->stop_sent = false;
        return;
    }
    if (!active) {
        s->speaking = false;
        return;
    }
    if (!s->stop_sent && (!allowed || age >= VOICE_LIMIT_MS) &&
        app_xiaozhi_post(session, APP_XIAOZHI_VOICE_CANCEL) == APP_XIAOZHI_OK)
        s->stop_sent = true;
}
