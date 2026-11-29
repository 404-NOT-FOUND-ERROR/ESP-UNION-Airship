// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "app_expression_player.h"
typedef struct ui_face_raster *ui_face_raster_t;
typedef enum { UI_FACE_PLAY, UI_FACE_LISTEN, UI_FACE_CANCEL } ui_face_command_t;
ui_face_raster_t ui_face_raster_create(uint32_t now_ms);
bool ui_face_raster_active(ui_face_raster_t r,bool active,uint32_t now_ms);
bool ui_face_raster_command(ui_face_raster_t r,ui_face_command_t command,const char *emote,uint32_t now_ms);
/* The display owner alone promotes completed buffers. Its front image stays
 * immutable through the complete paint; poll/draw/destroy share that owner. */
bool ui_face_raster_poll(ui_face_raster_t r,uint32_t now_ms);
bool ui_face_raster_draw(ui_face_raster_t r,unsigned x,unsigned y,unsigned w,unsigned h,void *pixels,size_t stride);
void ui_face_raster_read(ui_face_raster_t r,app_expression_player_snapshot_t *out);
/* A timeout retains the worker and all resources for a later join. */
bool ui_face_raster_destroy(ui_face_raster_t *r);
