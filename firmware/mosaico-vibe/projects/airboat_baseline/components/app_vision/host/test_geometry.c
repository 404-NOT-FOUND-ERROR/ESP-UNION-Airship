// SPDX-License-Identifier: Apache-2.0
#include <assert.h>
#include <stdio.h>
#include "vision_geometry.h"
#include "app_vision.h"
#include "app_person_follow.h"

int main(void)
{
    vision_geometry_t g = {0};
    assert(vision_geometry_init(1280U, 720U, true, &g));
    assert((uint32_t)(720U * g.scale) == g.width);
    assert((uint32_t)(1280U * g.scale) == g.height);
    assert(g.width * 16U == g.height * 9U);
    assert(g.capacity >= (size_t)g.width * g.height * 3U &&
           g.capacity - (size_t)g.width * g.height * 3U < VISION_BUFFER_ALIGNMENT);
    assert(g.capacity % VISION_BUFFER_ALIGNMENT == 0U);
    // The old single MMAP allocation already exceeded the measured largest block.
    // The old 1.14.0 heap was too small for 720p; the current Flash-resident
    // code/model layout was measured with over 13 MiB contiguous PSRAM.
    const size_t measured_largest = 13893632U;
    assert(1280U * 720U * 2U > 1835008U);
    assert(1280U * 720U * 2U + g.capacity < measured_largest);
    puts("PASS full 720p photo field, exact PPA ratio, bounded capture buffers");

    assert(!vision_geometry_init(640U, 480U, true, &g));
    assert(!vision_geometry_init(0U, 480U, true, &g));
    assert(!vision_geometry_init(640U, 480U, true, NULL));
    assert(vision_geometry_frame_valid(1280U, 720U, 2560U, 1843200U));
    assert(vision_geometry_frame_valid(1280U, 720U, 2624U, 1889280U));
    assert(!vision_geometry_frame_valid(1280U, 720U, 2560U, 1843199U));
    assert(!vision_geometry_frame_valid(1280U, 720U, 2558U, 1843200U));
    assert(!vision_geometry_frame_valid(1280U, 720U, 2561U, 1843920U));
    assert(!vision_geometry_frame_valid(1280U, 720U, UINT32_MAX, SIZE_MAX));
    assert(!vision_geometry_frame_valid(1280U, 0U, 2560U, SIZE_MAX));
    assert(!vision_geometry_frame_valid(640U, 480U, 1280U, 614400U));
    puts("PASS unsupported modes, truncated frames, padded rows and stride overflow are checked");

    app_person_follow_mapping_t map;
    assert(vision_geometry_init(1280U, 720U, false, &g));
    assert(g.width == 180U && g.height == 320U && g.capacity == 172800U);
    assert((uint32_t)(720U * g.scale) == g.width);
    assert((uint32_t)(1280U * g.scale) == g.height);
    const app_person_follow_rect_t viewport = {114, 4, 366, 452};
    assert(app_person_follow_mapping_init(&map, g.width, g.height, viewport));
    // This box sits entirely outside the old centered 640x360 sensor window.
    const app_person_follow_rect_t person = {0, 64, 20, 256};
    app_person_follow_rect_t screen = {0};
    assert(app_person_follow_map_box(&map, person, &screen));
    assert(screen.x1 == 114 && screen.y1 == 93 && screen.x2 == 142 && screen.y2 == 362);
    assert(app_person_follow_hit_test(&map, person, 114, 242));
    assert(!app_person_follow_hit_test(&map, person, 113, 242));
    assert(!app_person_follow_hit_test(&map, person, 142, 242));
    assert(app_person_follow_map_box(&map, (app_person_follow_rect_t){0, 0, 180, 320}, &screen));
    assert(screen.x1 == viewport.x1 && screen.y1 == viewport.y1 &&
           screen.x2 == viewport.x2 && screen.y2 == viewport.y2);
    assert(1280U * 720U * 2U + g.capacity +
           APP_VISION_PREVIEW_SLOTS * APP_VISION_PREVIEW_WIDTH * APP_VISION_PREVIEW_HEIGHT * 2U +
           590000U < measured_largest);
    puts("PASS full-frame preview bounds, edge-box touch alignment and buffer budget");
    return 0;
}
