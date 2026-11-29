// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "app_face_motion.h"
#include <stdbool.h>

typedef struct afm_renderer *afm_renderer_handle_t;
/* One instance, owned by the existing player. Fixed row workspace, no frame cache. */
afm_renderer_handle_t afm_renderer_create(const app_face_pack_t *pack);
void afm_renderer_destroy(afm_renderer_handle_t renderer);
bool afm_renderer_set(afm_renderer_handle_t renderer, const app_face_clip_t *clip, uint16_t frame);
/* Compact pose-to-pose bridge; the caller retains both immutable clips. */
bool afm_renderer_bridge(afm_renderer_handle_t renderer, const app_face_clip_t *from,
    uint16_t from_frame, const app_face_clip_t *to, uint16_t to_frame, uint16_t progress);
bool afm_renderer_row(afm_renderer_handle_t renderer, uint16_t row, uint16_t *rgb565);
size_t afm_renderer_workspace_bytes(void);
