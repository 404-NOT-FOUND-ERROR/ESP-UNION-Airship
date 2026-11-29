// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "app_xiaozhi.h"
#include <stddef.h>

#define DIALOGUE_LINE_BYTES 136U
#define DIALOGUE_LINE_CELLS 44U
#define DIALOGUE_PAGE_MS 5000U
typedef struct {
    uint32_t generation, sentence, user_started_ms;
    uint16_t page, pages;
    bool visible;
    char line[2][DIALOGUE_LINE_BYTES];
    char emotion[APP_XIAOZHI_EMOTION_BYTES];
} dialogue_layout_t;

/** Single GSP owner. Uses played sample time for reply pages, wall time for STT. */
void dialogue_layout_update(dialogue_layout_t *s, const app_xiaozhi_snapshot_t *voice,
    const app_xiaozhi_dialogue_t *text, uint32_t now_ms);
