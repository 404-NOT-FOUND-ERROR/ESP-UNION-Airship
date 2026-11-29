// SPDX-License-Identifier: Apache-2.0
#include "vision_geometry.h"

bool vision_geometry_init(uint32_t source_width, uint32_t source_height, bool photo,
                          vision_geometry_t *out)
{
    if (!out || source_width != VISION_SOURCE_WIDTH || source_height != VISION_SOURCE_HEIGHT)
        return false;
    const uint32_t width = photo ? VISION_PHOTO_WIDTH : VISION_DETECT_WIDTH;
    const uint32_t height = photo ? VISION_PHOTO_HEIGHT : VISION_DETECT_HEIGHT;
    const size_t bytes = (size_t)width * height * 3U;
    *out = (vision_geometry_t) {
        .width = width, .height = height, .scale = photo ? 0.375f : 0.25f,
        .capacity = (bytes + VISION_BUFFER_ALIGNMENT - 1U) & ~(size_t)(VISION_BUFFER_ALIGNMENT - 1U),
    };
    return true;
}

bool vision_geometry_frame_valid(uint32_t width, uint32_t height,
                                 uint32_t stride_bytes, size_t available)
{
    if (width != VISION_SOURCE_WIDTH || height != VISION_SOURCE_HEIGHT ||
        stride_bytes < width * 2U || stride_bytes % 2U != 0U ||
        stride_bytes / 2U > UINT16_MAX || (size_t)stride_bytes > SIZE_MAX / height)
        return false;
    return available >= (size_t)stride_bytes * height;
}
