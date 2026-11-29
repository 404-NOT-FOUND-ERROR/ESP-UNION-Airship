// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "app_face_motion.h"

typedef struct {
    const uint8_t *data;
    size_t bytes;
    const char *file;
} app_companion_asset_t;

typedef struct {
    const char *name;
    const app_companion_asset_t *asset;
    uint16_t period_ms;
    bool loop;
    /** Optional loop window in image frames, end excluded. Zero end loops all frames. */
    uint16_t loop_start;
    uint16_t loop_end;
    /** Scale the entire square image to the face canvas. */
    bool fill_square;
    /** AFM body asset; NULL for legacy EAF and standalone listen overlay. */
    const app_face_clip_t *motion;
} app_companion_emote_t;

/** Immutable flash/host catalog; pointers remain valid for process lifetime. */
const app_companion_emote_t *app_companion_assets_find(const char *name);
const app_companion_asset_t *app_companion_assets_listen(void);
size_t app_companion_assets_count(void);
const app_companion_emote_t *app_companion_assets_at(size_t index);
const char *app_companion_catalog_sha256(void);
