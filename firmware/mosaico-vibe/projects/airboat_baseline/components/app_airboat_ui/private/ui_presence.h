// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "app_follow_source.h"
#include "app_response.h"
#include "app_xiaozhi.h"

typedef enum { UI_PRESENCE_UNKNOWN, UI_PRESENCE_EMPTY, UI_PRESENCE_PERSON } ui_presence_state_t;

typedef struct {
    app_vision_handle_t camera;
    app_vision_snapshot_t frame;
    uint32_t epoch, sequence, sample_since, last_sample, retry_at, reaction_at, reaction_count;
    uint32_t voice_at, voice_generation;
    uint8_t samples;
    bool closing, retry, enabled, unsupported, armed, pending, sample_person, speaking, stop_sent;
    ui_presence_state_t visible;
} ui_presence_t;

/** GSP thread. Camera polls never wait for the vision worker. */
void ui_presence_poll(ui_presence_t *s, bool wanted, uint32_t now);
/** True only for a fresh, confirmed entry edge. */
bool ui_presence_spotted(ui_presence_t *s, uint32_t now);
/** Call before starting or canceling speech. Returns true once per entry. */
bool ui_presence_voice_due(ui_presence_t *s, bool allowed, uint32_t now);
void ui_presence_voice_started(ui_presence_t *s, uint32_t generation, uint32_t now);
void ui_presence_voice_tick(ui_presence_t *s, app_xiaozhi_handle_t session,
    const app_xiaozhi_snapshot_t *chat, bool allowed, uint32_t now);
const app_xiaozhi_prompt_t *ui_presence_prompt(void);
