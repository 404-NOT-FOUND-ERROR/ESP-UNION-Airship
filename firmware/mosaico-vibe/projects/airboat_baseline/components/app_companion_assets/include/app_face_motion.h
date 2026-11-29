// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdint.h>
#include <stddef.h>

/* Immutable, build-validated AFM1 catalog. Coordinates are native 480px. */
typedef struct {
    uint16_t sprite, x, y, right, bottom, flip;
} app_face_ref_t;
#define APP_FACE_NO_SPRITE UINT16_MAX
typedef struct { app_face_ref_t layers[4], accent; } app_face_pose_t;
typedef struct {
    uint16_t width, height;
    uint32_t offset, bytes;
    const uint32_t *palette; /* 0xRRGGBBAA; NULL means a4rle. */
    uint16_t palette_count;
} app_face_sprite_t;
typedef struct {
    const app_face_pose_t *entry, *body, *exit;
    uint16_t body_frames, transition_frames;
    uint32_t color;
} app_face_clip_t;
typedef struct {
    const uint8_t *data;
    size_t bytes;
    const app_face_sprite_t *sprites;
    uint16_t sprite_count;
    uint32_t base_color;
} app_face_pack_t;
const app_face_pack_t *app_companion_face_pack(void);
