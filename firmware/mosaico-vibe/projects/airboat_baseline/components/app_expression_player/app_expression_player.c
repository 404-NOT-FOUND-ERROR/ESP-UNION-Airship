// SPDX-License-Identifier: Apache-2.0
#include "app_expression_player.h"
#include <stdlib.h>
#include <string.h>
#include "app_companion_assets.h"
#include "eaf_decoder.h"
#include "afm_renderer.h"
#include "listen_overlay_rgb565.h"

#define FACE_PIXELS (360U * 360U)
#define LISTEN_PIXELS (100U * 46U)
#define LISTEN_FPS 15U
#define LOGICAL_SIDE 360U
#define MAPPED_VIEWPORT_WIDTH 480U
#define POSE_BRIDGE_MS 160U

struct app_expression_player {
    eaf_decoder_handle_t base_decoder;
    eaf_decoder_handle_t listen_decoder;
    afm_renderer_handle_t motion;
    const app_face_clip_t *bridge_from;
    const app_companion_emote_t *pending;
    uint16_t bridge_frame;
    uint32_t bridge_started_ms;
    bool bridging;
    uint16_t row_pixels[MAPPED_VIEWPORT_WIDTH];
    const app_companion_emote_t *emote;
    const app_companion_asset_t *loaded;
    eaf_info_t info;
    eaf_info_t listen_info;
    eaf_frame_t base;
    eaf_frame_t overlay;
    app_expression_player_snapshot_t snapshot;
    uint32_t started_ms;
    uint32_t listen_started_ms;
    uint16_t map_width, map_side, map_image_width;
    bool map_fill;
    int16_t logical_x[MAPPED_VIEWPORT_WIDTH];
    uint16_t image_x[MAPPED_VIEWPORT_WIDTH];
};

static bool select_emote(struct app_expression_player *player, const char *name, uint32_t now_ms)
{
    const app_companion_emote_t *emote = app_companion_assets_find(name);
    if (emote == NULL) return false;
    if (emote->motion != NULL) {
        /* Finish the bounded current bridge before accepting the latest retarget.
         * This preserves a renderable pose under rapid requests without a frame snapshot. */
        if (player->bridging) { player->pending=emote; return true; }
        if (player->emote && player->emote->motion && player->snapshot.playing &&
            player->snapshot.frame+1U<player->snapshot.frames) {
            player->bridge_from=player->emote->motion;
            player->bridge_frame=player->snapshot.frame;
            player->bridge_started_ms=now_ms;
            player->bridging=true;
        }
        player->info.frames=(uint16_t)(emote->motion->body_frames+2U*emote->motion->transition_frames);
        if (!(player->bridging?afm_renderer_bridge(player->motion,player->bridge_from,player->bridge_frame,
                emote->motion,0U,0U):afm_renderer_set(player->motion,emote->motion,0U))) {
            player->snapshot.failed=true;return false;
        }
        player->loaded=emote->asset;
        goto selected;
    }
    if (player->loaded != emote->asset) {
        if (!eaf_decoder_open(player->base_decoder, emote->asset->data, emote->asset->bytes) ||
            !eaf_decoder_info(player->base_decoder, &player->info)) {
            player->snapshot.failed = true;
            return false;
        }
        player->loaded = emote->asset;
    }
    if (emote->loop_end != 0U &&
        (emote->loop_start >= emote->loop_end || emote->loop_end > player->info.frames)) {
        player->snapshot.failed = true;
        return false;
    }
    if (!eaf_decoder_frame(player->base_decoder, 0U, &player->base)) {
        player->snapshot.failed = true;
        return false;
    }
selected:
    player->emote = emote;
    player->started_ms = now_ms;
    player->snapshot.emote = emote->name;
    player->snapshot.frame = 0U;
    player->snapshot.frames = player->info.frames;
    player->snapshot.playing = true;
    ++player->snapshot.generation;
    ++player->snapshot.decoded_frames;
    return true;
}

app_expression_player_handle_t app_expression_player_create(uint32_t now_ms)
{
    struct app_expression_player *player = calloc(1U, sizeof(*player));
    if (player == NULL) return NULL;
    const app_face_pack_t *motion_pack=app_companion_face_pack();
    if (motion_pack) player->motion=afm_renderer_create(motion_pack);
    else player->base_decoder = eaf_decoder_create(FACE_PIXELS);
    player->listen_decoder = eaf_decoder_create(LISTEN_PIXELS);
    const app_companion_asset_t *listen = app_companion_assets_listen();
    player->snapshot.active = true;
    if ((player->motion == NULL && player->base_decoder == NULL) || player->listen_decoder == NULL ||
        !eaf_decoder_open(player->listen_decoder, listen->data, listen->bytes) ||
        !eaf_decoder_info(player->listen_decoder, &player->listen_info) ||
        !eaf_decoder_frame(player->listen_decoder, 0U, &player->overlay) ||
        !select_emote(player, "neutral", now_ms)) {
        app_expression_player_destroy(player);
        return NULL;
    }
    return player;
}

void app_expression_player_destroy(app_expression_player_handle_t player)
{
    if (player == NULL) return;
    eaf_decoder_destroy(player->base_decoder);
    afm_renderer_destroy(player->motion);
    eaf_decoder_destroy(player->listen_decoder);
    free(player);
}

bool app_expression_player_play(app_expression_player_handle_t player, const char *emote, uint32_t now_ms)
{
    if (player == NULL || !player->snapshot.active || player->snapshot.failed) return false;
    /* The authored idle loop already blinks. The legacy quiet cue need not restart it. */
    if (emote != NULL && player->emote->loop && !player->snapshot.listening &&
        strcmp(emote, "neutral") == 0 && strcmp(player->emote->name, emote) == 0) return true;
    const bool ok=select_emote(player, emote, now_ms);
    if(ok)player->snapshot.listening=false;
    return ok;
}

bool app_expression_player_listen(app_expression_player_handle_t player, uint32_t now_ms)
{
    if (!app_expression_player_play(player, "neutral", now_ms)) return false;
    if (!eaf_decoder_frame(player->listen_decoder, 0U, &player->overlay)) {
        player->snapshot.failed = true;
        return false;
    }
    player->snapshot.listening = true;
    player->snapshot.listen_frame = 0U;
    player->listen_started_ms = now_ms;
    ++player->snapshot.decoded_frames;
    return true;
}

bool app_expression_player_cancel(app_expression_player_handle_t player, uint32_t now_ms)
{
    if (player == NULL || player->snapshot.failed) return false;
    ++player->snapshot.cancellations;
    player->snapshot.listening=false;
    return select_emote(player, "neutral", now_ms);
}

bool app_expression_player_set_active(app_expression_player_handle_t player, bool active, uint32_t now_ms)
{
    if (player == NULL) return false;
    if (active == player->snapshot.active) return !player->snapshot.failed;
    if (player->snapshot.failed) return false;
    if (!active) {
        player->bridging=false;player->pending=NULL;player->bridge_from=NULL;
        player->snapshot.listening = false;
        player->snapshot.playing = false;
        ++player->snapshot.cancellations;
        ++player->snapshot.generation;
    } else if (!select_emote(player, "neutral", now_ms)) return false;
    player->snapshot.active = active;
    return true;
}

bool app_expression_player_tick(app_expression_player_handle_t player, uint32_t now_ms)
{
    if (player == NULL || !player->snapshot.active || player->snapshot.failed) return false;
    bool changed = false;
    if (player->bridging) {
        const uint32_t elapsed=(uint32_t)(now_ms-player->bridge_started_ms);
        if (elapsed<POSE_BRIDGE_MS) {
            if (!afm_renderer_bridge(player->motion,player->bridge_from,player->bridge_frame,
                    player->emote->motion,0U,(uint16_t)(elapsed*256U/POSE_BRIDGE_MS))) {
                player->snapshot.failed=true;return false;
            }
            /* Do not restart response/body owners: this is solely display sampling. */
            changed=true;
        } else {
            player->bridging=false;
            player->started_ms=player->bridge_started_ms+POSE_BRIDGE_MS;
            if (player->pending) {
                const char *name=player->pending->name;player->pending=NULL;
                if (!select_emote(player,name,now_ms))return false;
            } else if (!afm_renderer_set(player->motion,player->emote->motion,0U)) {
                player->snapshot.failed=true;return false;
            }
            changed=true;
        }
    }
    if (player->snapshot.playing && !player->bridging) {
        const uint32_t elapsed_frame = (uint32_t)(now_ms - player->started_ms) / player->emote->period_ms;
        uint16_t frame;
        if (!player->emote->loop && elapsed_frame >= player->info.frames) {
            ++player->snapshot.completed;
            /* DeskBot holds a once-only expression until the next response cue. */
            player->snapshot.playing = false;
            frame = player->info.frames - 1U;
        } else if (player->emote->motion && player->emote->loop &&
                   elapsed_frame >= player->emote->motion->transition_frames) {
            const uint16_t start=player->emote->motion->transition_frames;
            frame=(uint16_t)(start+(elapsed_frame-start)%player->emote->motion->body_frames);
        } else if (player->emote->loop && player->emote->loop_end != 0U && elapsed_frame >= player->emote->loop_end) {
            const uint16_t start = player->emote->loop_start;
            frame = (uint16_t)(start + (elapsed_frame - start) % (player->emote->loop_end - start));
        } else {
            frame = (uint16_t)(elapsed_frame % player->info.frames);
        }
        if (frame != player->snapshot.frame) {
            if (!(player->emote->motion?afm_renderer_set(player->motion,player->emote->motion,frame):
                    eaf_decoder_frame(player->base_decoder, frame, &player->base))) {
                player->snapshot.failed = true;
                return false;
            }
            player->snapshot.frame = frame;
            ++player->snapshot.decoded_frames;
            changed = true;
        }
    }
    if (player->snapshot.listening) {
        const uint16_t frame = (uint16_t)(((uint64_t)(uint32_t)(now_ms - player->listen_started_ms) *
                                          LISTEN_FPS / 1000U) % player->listen_info.frames);
        if (frame != player->snapshot.listen_frame) {
            if (!eaf_decoder_frame(player->listen_decoder, frame, &player->overlay)) {
                player->snapshot.failed = true;
                return false;
            }
            player->snapshot.listen_frame = frame;
            ++player->snapshot.decoded_frames;
            changed = true;
        }
    }
    return changed;
}

bool app_expression_player_read(app_expression_player_handle_t player, app_expression_player_snapshot_t *out)
{
    if (player == NULL || out == NULL) return false;
    *out = player->snapshot;
    return true;
}

static bool sample_frame(const eaf_frame_t *frame, int x, int y, uint16_t *pixel)
{
    if (x < 0 || y < 0 || x >= frame->width || y >= frame->height) return false;
    const uint8_t index = frame->indices[(size_t)y * frame->width + (size_t)x];
    if (frame->opaque[index] == 0U) return false;
    *pixel = frame->colors[index];
    return true;
}

static bool draw_motion(struct app_expression_player *player,uint16_t vw,uint16_t vh,
    uint16_t x,uint16_t y,uint16_t width,uint16_t height,void *pixels,size_t stride)
{
    const unsigned side=vw<vh?vw:vh;
    const int ox=(vw-side)/2U,oy=(vh-side)/2U;
    unsigned previous=UINT32_MAX;
    for (unsigned row=0;row<height;++row) {
        uint16_t *dest=(uint16_t *)((uint8_t *)pixels+row*stride);
        const int local_y=(int)y+(int)row-oy;
        if(local_y<0 || local_y>=(int)side) {memset(dest,0,width*2U);continue;}
        const unsigned sy=(unsigned)local_y*480U/side;
        if(previous!=sy) {
            if(!afm_renderer_row(player->motion,(uint16_t)sy,player->row_pixels))return false;
            previous=sy;
        }
        if(!player->snapshot.listening && vw==480U && vh==480U) {
            memcpy(dest,player->row_pixels+x,width*2U);continue;
        }
        for(unsigned col=0;col<width;++col) {
            const int local_x=(int)x+(int)col-ox;
            uint16_t color=0U;
            if(local_x>=0 && local_x<(int)side) {
                color=player->row_pixels[(unsigned)local_x*480U/side];
                if(player->snapshot.listening) {
                    uint16_t mask=0;
                    if(sample_frame(&player->overlay,local_x*360/(int)side-130,
                            local_y*360/(int)side-25,&mask)) color=airboat_listen_over_rgb565(color,mask);
                }
            }
            dest[col]=color;
        }
    }
    return true;
}

bool app_expression_player_draw(app_expression_player_handle_t player, uint16_t viewport_width,
    uint16_t viewport_height, uint16_t x, uint16_t y, uint16_t width, uint16_t height,
    void *pixels, size_t stride_bytes)
{
    if (player == NULL || pixels == NULL || viewport_width == 0U || viewport_height == 0U ||
        x > viewport_width || width > viewport_width - x || y > viewport_height ||
        height > viewport_height - y || stride_bytes < (size_t)width * 2U || stride_bytes % 2U != 0U) return false;
    if(player->emote->motion) return draw_motion(player,viewport_width,viewport_height,
        x,y,width,height,pixels,stride_bytes);
    const unsigned side = viewport_width < viewport_height ? viewport_width : viewport_height;
    const int offset_x = (viewport_width - side) / 2U;
    const int offset_y = (viewport_height - side) / 2U;
    const bool fill = player->emote->fill_square;
    const bool mirror = !fill && player->base.width < 200U && player->base.height > 60U;
    const int base_x = mirror ? 10 : ((int)LOGICAL_SIDE - player->base.width) / 2;
    const int base_y = ((int)LOGICAL_SIDE - player->base.height) / 2 + (mirror ? 10 : 0);
    /* Reuse exact nearest-neighbour column coordinates across rows and tiles.
     * Two integer divisions per pixel dominated the 480-square device raster.
     * Larger caller viewports keep the original, unrestricted calculation. */
    const bool mapped = viewport_width <= MAPPED_VIEWPORT_WIDTH;
    if (mapped && (player->map_width != viewport_width || player->map_side != side ||
        player->map_image_width != player->base.width || player->map_fill != fill)) {
        for (unsigned col = 0; col < viewport_width; ++col) {
            const int local_x = (int)col - offset_x;
            player->logical_x[col] = local_x >= 0 && local_x < (int)side ?
                (int16_t)(local_x * (int)LOGICAL_SIDE / (int)side) : -1;
            player->image_x[col] = local_x >= 0 && local_x < (int)side ?
                (uint16_t)(local_x * player->base.width / (int)side) : 0U;
        }
        player->map_width = viewport_width;
        player->map_side = (uint16_t)side;
        player->map_image_width = player->base.width;
        player->map_fill = fill;
    }
    for (unsigned row = 0U; row < height; ++row) {
        uint16_t *dest = (uint16_t *)((uint8_t *)pixels + row * stride_bytes);
        const int local_y = y + (int)row - offset_y;
        const int logical_y = local_y >= 0 ? local_y * (int)LOGICAL_SIDE / (int)side : -1;
        const int image_y = fill ? local_y * player->base.height / (int)side : logical_y - base_y;
        if (mapped && fill && !player->snapshot.failed && !player->snapshot.listening &&
            local_y >= 0 && local_y < (int)side) {
            const uint8_t *source = player->base.indices + (size_t)image_y * player->base.width;
            for (unsigned col = 0; col < width; ++col) {
                const unsigned at = x + col;
                const uint8_t index = source[player->image_x[at]];
                dest[col] = player->logical_x[at] >= 0 && player->base.opaque[index] ?
                    player->base.colors[index] : 0U;
            }
            continue;
        }
        for (unsigned col = 0U; col < width; ++col) {
            uint16_t color = 0U;
            const int local_x = x + (int)col - offset_x;
            if (!player->snapshot.failed && local_x >= 0 && local_x < (int)side && local_y >= 0 && local_y < (int)side) {
                const int logical_x = mapped ? player->logical_x[x + col] :
                    local_x * (int)LOGICAL_SIDE / (int)side;
                const int image_x = fill ? (mapped ? player->image_x[x + col] :
                    local_x * player->base.width / (int)side) : logical_x - base_x;
                (void)sample_frame(&player->base, image_x, image_y, &color);
                if (mirror) (void)sample_frame(&player->base, (int)LOGICAL_SIDE - base_x - 1 - logical_x,
                                                logical_y - base_y, &color);
                if (player->snapshot.listening) {
                    (void)sample_frame(&player->overlay, logical_x - 130, logical_y - 25, &color);
                }
            }
            dest[col] = color;
        }
    }
    return true;
}
