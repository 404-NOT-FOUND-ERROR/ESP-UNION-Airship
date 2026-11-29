// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "app_xiaozhi.h"
#include "app_audio_voice.h"
#include "esp_xiaozhi_chat.h"
#include <stdatomic.h>

typedef struct {
    app_audio_handle_t audio;
    app_audio_voice_snapshot_t audio_snapshot;
    app_opus_packet_t packet;
    atomic_bool accepting;
    atomic_bool reply_started;
    atomic_bool reply_ended;
    atomic_bool speech_ended;
    atomic_bool prompt_active;
    atomic_bool cancel;
    atomic_int callback_error;
    atomic_uint generation;
    atomic_uint serial;
    atomic_uint primed_generation;
    atomic_uint primed_ms;
    uint32_t changed_ms;
    uint32_t handoff_generation; /* Worker only: finish this reply without relistening. */
    uint32_t requested_ms;
    uint32_t last_progress_ms;
    uint32_t last_played_samples;
    const char *failure_stage; /* Worker-owned static label; no callback payload. */
    bool requested, begun, stopped_listening, resuming, reply_observed;
    const app_xiaozhi_prompt_t *prompt;
    size_t prompt_offset;
    uint32_t prompt_packet_ms;
} session_voice_t;

void session_voice_init(session_voice_t *s, app_audio_handle_t audio);
app_audio_result_t session_voice_prime(session_voice_t *s, uint32_t now);
app_audio_result_t session_voice_prime_reply(session_voice_t *s, uint32_t now);
void session_voice_prompt(session_voice_t *s, app_xiaozhi_snapshot_t *snapshot,
                           const app_xiaozhi_prompt_t *prompt, uint32_t now);
bool session_voice_prompt_valid(const app_xiaozhi_prompt_t *prompt);
void session_voice_cancel_local(session_voice_t *s);
bool session_voice_active(const app_xiaozhi_snapshot_t *snapshot);
void session_voice_silence(session_voice_t *s);
void session_voice_action(session_voice_t *s, app_xiaozhi_snapshot_t *snapshot,
                          app_xiaozhi_action_t action, uint32_t now);
esp_err_t session_voice_step(session_voice_t *s, esp_xiaozhi_chat_handle_t chat,
                             app_xiaozhi_snapshot_t *snapshot, uint32_t now);
void session_voice_tts(session_voice_t *s, const esp_xiaozhi_chat_tts_state_t *event);
void session_voice_recognized(session_voice_t *s);
void session_voice_packet(session_voice_t *s, const uint8_t *data, size_t size);
