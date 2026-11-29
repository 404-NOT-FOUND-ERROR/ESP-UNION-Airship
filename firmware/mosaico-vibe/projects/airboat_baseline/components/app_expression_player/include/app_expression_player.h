// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct app_expression_player *app_expression_player_handle_t;
typedef struct {
    const char *emote;
    uint32_t generation;
    uint32_t decoded_frames;
    uint32_t completed;
    uint32_t cancellations;
    uint16_t frame;
    uint16_t frames;
    uint16_t listen_frame;
    bool active;
    bool playing;
    bool listening;
    bool failed;
} app_expression_player_snapshot_t;

/** Single owner; AFM uses bounded sprite row checkpoints, EAF only for the listen mask. */
app_expression_player_handle_t app_expression_player_create(uint32_t now_ms);
void app_expression_player_destroy(app_expression_player_handle_t player);
bool app_expression_player_play(app_expression_player_handle_t player, const char *emote, uint32_t now_ms);
bool app_expression_player_listen(app_expression_player_handle_t player, uint32_t now_ms);
bool app_expression_player_cancel(app_expression_player_handle_t player, uint32_t now_ms);
bool app_expression_player_set_active(app_expression_player_handle_t player, bool active, uint32_t now_ms);
/** Sample real elapsed time once; return true if the visible frame changed. */
bool app_expression_player_tick(app_expression_player_handle_t player, uint32_t now_ms);
bool app_expression_player_read(app_expression_player_handle_t player, app_expression_player_snapshot_t *out);
/** Draw a clipped RGB565 region in a viewport; x/y are local to that viewport. */
bool app_expression_player_draw(app_expression_player_handle_t player, uint16_t viewport_width,
    uint16_t viewport_height, uint16_t x, uint16_t y, uint16_t width, uint16_t height,
    void *pixels, size_t stride_bytes);
