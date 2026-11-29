// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define APP_XIAOZHI_TEXT_BYTES 384U
#define APP_XIAOZHI_EMOTION_BYTES 24U

/** UTF-8 copies. Packet offsets refer to negotiated downlink frames, not words. */
typedef struct {
    uint32_t generation;
    uint32_t revision;
    uint32_t emotion_sequence; /* Advances when an emotion cue reaches local playback. */
    uint32_t sentence;
    uint32_t sentence_packet;
    uint32_t next_sentence_packet; /* UINT32_MAX until the next sentence arrives. */
    uint32_t dropped_cues;
    uint32_t truncated_texts;
    bool speaking; /* At least one sample has reached the local playback owner. */
    char user[APP_XIAOZHI_TEXT_BYTES];
    char assistant[APP_XIAOZHI_TEXT_BYTES];
    char emotion[APP_XIAOZHI_EMOTION_BYTES];
} app_xiaozhi_dialogue_t;
