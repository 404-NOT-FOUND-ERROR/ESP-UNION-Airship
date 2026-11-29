// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "app_experience.h"
#include "app_remote.h"
#include "app_xiaozhi.h"

typedef struct {
    app_experience_t scene;
    app_remote_handle_t remote;
    app_xiaozhi_handle_t session;
    app_audio_handle_t audio;
    int64_t unix_s;
    uint32_t now_ms;
    bool time_context_open;
    bool close_after_booking;
    uint32_t intro_reply_turns, booking_reply_turns, completed_turns;
    uint32_t waiting_since, observed_generation;
    bool waiting;
} ui_experience_t;
void ui_experience_init(ui_experience_t *s, app_remote_handle_t remote, app_xiaozhi_handle_t session);
void ui_experience_attach_audio(ui_experience_t *s, app_audio_handle_t audio);
void ui_experience_tick(ui_experience_t *s, const app_xiaozhi_snapshot_t *chat,
    bool available, bool home, bool manual, uint32_t now);
