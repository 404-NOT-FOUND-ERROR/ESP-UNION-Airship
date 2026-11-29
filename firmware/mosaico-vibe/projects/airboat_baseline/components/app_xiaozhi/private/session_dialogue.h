// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "app_xiaozhi_dialogue.h"
#include <stddef.h>

#define SESSION_DIALOGUE_CUES 16U
typedef struct {
    uint32_t packet;
    uint32_t sentence;
    uint32_t emotion_sequence;
    char text[APP_XIAOZHI_TEXT_BYTES];
    char emotion[APP_XIAOZHI_EMOTION_BYTES];
} session_dialogue_cue_t;
/** Protected by the session mutex. All payload storage belongs to this instance. */
typedef struct {
    app_xiaozhi_dialogue_t view;
    session_dialogue_cue_t cues[SESSION_DIALOGUE_CUES];
    char pending_emotion[APP_XIAOZHI_EMOTION_BYTES];
    uint32_t packet_base;
    uint32_t serial;
    uint32_t emotion_serial;
    uint8_t head, count;
    bool started;
} session_dialogue_t;

/* Copies valid UTF-8, replaces malformed input, appends ... on truncation. */
bool session_dialogue_copy(char *out, size_t size, const char *text);
void session_dialogue_reset(session_dialogue_t *s, uint32_t generation);
void session_dialogue_user(session_dialogue_t *s, const char *text);
void session_dialogue_emotion(session_dialogue_t *s, uint32_t packets, const char *emotion);
void session_dialogue_start(session_dialogue_t *s, uint32_t packets);
void session_dialogue_sentence(session_dialogue_t *s, uint32_t packets, const char *text);
void session_dialogue_present(session_dialogue_t *s, uint32_t generation,
    uint32_t played_samples, uint32_t sample_rate, uint32_t frame_ms, bool playing);
