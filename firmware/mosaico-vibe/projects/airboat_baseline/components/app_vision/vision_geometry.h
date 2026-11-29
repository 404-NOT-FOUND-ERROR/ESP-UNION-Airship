// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define VISION_SOURCE_WIDTH 1280U
#define VISION_SOURCE_HEIGHT 720U
#define VISION_BUFFER_ALIGNMENT 128U
#define VISION_PHOTO_WIDTH 270U
#define VISION_PHOTO_HEIGHT 480U
#define VISION_DETECT_WIDTH 180U
#define VISION_DETECT_HEIGHT 320U

typedef struct {
    uint32_t width, height;
    float scale;
    size_t capacity;
} vision_geometry_t;

// Rotate the full 720p input and scale both axes equally.
bool vision_geometry_init(uint32_t source_width, uint32_t source_height, bool photo,
                          vision_geometry_t *out);
// Validate the complete UYVY frame before cache maintenance or PPA access.
bool vision_geometry_frame_valid(uint32_t width, uint32_t height,
                                 uint32_t stride_bytes, size_t available);
