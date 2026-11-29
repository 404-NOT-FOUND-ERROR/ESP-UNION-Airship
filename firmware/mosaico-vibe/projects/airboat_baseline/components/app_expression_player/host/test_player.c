// SPDX-License-Identifier: Apache-2.0
#include <assert.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "app_expression_player.h"
#include "app_companion_assets.h"
#include "eaf_decoder.h"

static app_expression_player_snapshot_t snapshot(app_expression_player_handle_t p)
{
    app_expression_player_snapshot_t out;
    assert(app_expression_player_read(p, &out));
    assert(!out.failed);
    return out;
}

static void playback(void)
{
    app_expression_player_handle_t p = app_expression_player_create(UINT32_MAX - 100U);
    assert(p != NULL && snapshot(p).frames == 14U);
    assert(app_expression_player_tick(p, 49U) && snapshot(p).frame == 3U);
    assert(app_expression_player_play(p, "neutral", 1000U));
    assert(snapshot(p).frames == 14U);
    assert(app_expression_player_tick(p, 1650U) && snapshot(p).frame == 13U);
    (void)app_expression_player_tick(p, 1700U);
    assert(strcmp(snapshot(p).emote, "neutral") == 0 && snapshot(p).completed == 1U);
    assert(!snapshot(p).playing && snapshot(p).frame == 13U);
    assert(!app_expression_player_play(p, "unknown", 1701U));
    assert(strcmp(snapshot(p).emote, "neutral") == 0);
    assert(app_expression_player_play(p, "idle", 1700U));
    assert(app_expression_player_tick(p, 6100U));
    assert(!snapshot(p).playing && snapshot(p).frame == 87U);
    assert(app_expression_player_play(p, "happy", 7000U));
    assert(app_expression_player_tick(p, 9150U) && snapshot(p).frame == 1U);
    assert(app_expression_player_listen(p, 9200U));
    assert(app_expression_player_tick(p, 9350U));
    assert(snapshot(p).listening && snapshot(p).listen_frame == 2U && snapshot(p).frame == 3U);
    (void)app_expression_player_tick(p, 10100U);
    assert(snapshot(p).listening && !snapshot(p).playing && snapshot(p).frame == 13U);
    assert(snapshot(p).listen_frame == 13U);
    assert(app_expression_player_cancel(p, 10200U));
    assert(!snapshot(p).listening && snapshot(p).cancellations == 1U);
    assert(app_expression_player_play(p, "eat", 10300U));
    (void)app_expression_player_tick(p, 18000U);
    assert(strcmp(snapshot(p).emote, "eat") == 0 && !snapshot(p).playing);
    assert(app_expression_player_set_active(p, false, 18100U));
    const uint32_t decoded = snapshot(p).decoded_frames;
    assert(!app_expression_player_tick(p, 20000U));
    assert(snapshot(p).decoded_frames == decoded && !snapshot(p).active);
    assert(!app_expression_player_play(p, "happy", 20000U));
    assert(app_expression_player_set_active(p, true, 20100U));
    assert(strcmp(snapshot(p).emote, "neutral") == 0 && snapshot(p).frame == 0U);
    for (unsigned i = 0U; i < 50U; ++i) {
        assert(app_expression_player_play(p, "eat", 21000U + i * 200U));
        assert(app_expression_player_set_active(p, false, 21050U + i * 200U));
        assert(app_expression_player_set_active(p, true, 21100U + i * 200U));
    }
    app_expression_player_destroy(p);
    puts("playback_lifecycle: passed");
}

static uint64_t digest(const uint8_t *bytes, size_t count)
{
    uint64_t hash = UINT64_C(14695981039346656037);
    for (size_t i = 0U; i < count; ++i) hash = (hash ^ bytes[i]) * UINT64_C(1099511628211);
    return hash;
}

static void decode_catalog(void)
{
    eaf_decoder_handle_t decoder = eaf_decoder_create(360U * 360U);
    uint8_t *rgba = malloc(360U * 360U * 4U);
    assert(decoder != NULL && rgba != NULL);
    for (size_t i = 0U; i <= app_companion_assets_count(); ++i) {
        const app_companion_emote_t *emote = app_companion_assets_at(i);
        const app_companion_asset_t *asset = emote == NULL ? app_companion_assets_listen() : emote->asset;
        assert(eaf_decoder_open(decoder, asset->data, asset->bytes));
        eaf_info_t info;
        assert(eaf_decoder_info(decoder, &info) && info.metadata_frames == 1U);
        eaf_frame_t frame;
        for (uint16_t f = 0U; f < info.frames; ++f) {
            assert(eaf_decoder_frame(decoder, f, &frame));
            const size_t pixels = (size_t)frame.width * frame.height;
            for (size_t at = 0U; at < pixels; ++at) {
                const uint8_t index = frame.indices[at];
                const uint16_t color = frame.colors[index];
                const uint8_t r = color >> 11, g = (color >> 5) & 63, b = color & 31;
                rgba[at * 4U] = frame.opaque[index] ? (uint8_t)((r << 3) | (r >> 2)) : 0U;
                rgba[at * 4U + 1U] = frame.opaque[index] ? (uint8_t)((g << 2) | (g >> 4)) : 0U;
                rgba[at * 4U + 2U] = frame.opaque[index] ? (uint8_t)((b << 3) | (b >> 2)) : 0U;
                rgba[at * 4U + 3U] = frame.opaque[index] ? 255U : 0U;
            }
            printf("frame: %s %u %016" PRIx64 "\n", asset->file, f, digest(rgba, pixels * 4U));
        }
        assert(!eaf_decoder_frame(decoder, info.frames, &frame));
    }
    free(rgba);
    eaf_decoder_destroy(decoder);
}

static void malformed(void)
{
    const app_companion_asset_t *asset = app_companion_assets_find("happy")->asset;
    eaf_decoder_handle_t decoder = eaf_decoder_create(360U * 360U);
    assert(decoder != NULL);
    uint8_t *raw = malloc(asset->bytes);
    assert(raw != NULL);
    assert(!eaf_decoder_open(decoder, NULL, asset->bytes));
    for (size_t n = 0U; n < 64U; ++n) assert(!eaf_decoder_open(decoder, asset->data, n));
    memcpy(raw, asset->data, asset->bytes);
    raw[asset->bytes - 1U] ^= 1U;
    assert(!eaf_decoder_open(decoder, raw, asset->bytes));
    memcpy(raw, asset->data, asset->bytes);
    raw[16] = 0xffU; raw[17] = 0xffU; raw[18] = 0xffU; raw[19] = 0xffU;
    uint32_t sum = 0U;
    for (size_t i = 16U; i < asset->bytes; ++i) sum += raw[i];
    for (unsigned i = 0U; i < 4U; ++i) raw[8U+i] = (uint8_t)(sum >> (i*8U));
    assert(!eaf_decoder_open(decoder, raw, asset->bytes));
    /* A valid checksum cannot hide an RLE zero run or a wrong frame marker. */
    memcpy(raw, asset->data, asset->bytes);
    size_t image = 0U;
    for (size_t at = 16U; at + 20U < asset->bytes; ++at) {
        if (memcmp(raw + at, "ZZ_S", 4U) == 0) { image = at + 2U; break; }
    }
    assert(image != 0U);
    const unsigned blocks = raw[image + 14U] | (unsigned)raw[image + 15U] << 8;
    raw[image + 18U + blocks * 4U + 1024U + 1U] = 0U;
    sum = 0U;
    for (size_t i = 16U; i < asset->bytes; ++i) sum += raw[i];
    for (unsigned i = 0U; i < 4U; ++i) raw[8U+i] = (uint8_t)(sum >> (i*8U));
    assert(eaf_decoder_open(decoder, raw, asset->bytes));
    eaf_frame_t bad_frame;
    assert(!eaf_decoder_frame(decoder, 0U, &bad_frame));
    free(raw);
    eaf_decoder_destroy(decoder);
    decoder = eaf_decoder_create(1U);
    assert(decoder != NULL && !eaf_decoder_open(decoder, asset->data, asset->bytes));
    eaf_decoder_destroy(decoder);
    puts("malformed_and_capacity: passed");
}

static void layout(const char *directory)
{
    app_expression_player_handle_t p = app_expression_player_create(0U);
    uint16_t *full = malloc(360U * 360U * 2U);
    uint16_t *split = malloc(360U * 360U * 2U);
    assert(p != NULL && full != NULL && split != NULL);
    const char *names[] = {"happy", "eat", "look_left", "idle", "listen"};
    for (unsigned i = 0U; i < 5U; ++i) {
        if (i == 4U) assert(app_expression_player_listen(p, 0U));
        else assert(app_expression_player_play(p, names[i], 0U));
        (void)app_expression_player_tick(p, 250U);
        assert(app_expression_player_draw(p, 360U, 360U, 0U, 0U, 360U, 360U, full, 720U));
        for (unsigned y = 0U; y < 360U; y += 13U) {
            const unsigned height = 360U - y < 13U ? 360U - y : 13U;
            assert(app_expression_player_draw(p, 360U, 360U, 0U, (uint16_t)y, 360U,
                (uint16_t)height, split + y * 360U, 720U));
        }
        assert(memcmp(full, split, 360U * 360U * 2U) == 0);
        if (directory != NULL) {
            char *path = malloc(strlen(directory) + 64U);
            assert(path != NULL);
            sprintf(path, "%s/%s.rgb565", directory, names[i]);
            FILE *file = fopen(path, "wb");
            assert(file != NULL && fwrite(full, 2U, 360U * 360U, file) == 360U * 360U);
            fclose(file); free(path);
        }
    }
    assert(!app_expression_player_draw(p, 360U, 360U, 359U, 0U, 2U, 1U, full, 720U));
    assert(!app_expression_player_draw(p, 360U, 360U, 0U, 0U, 360U, 1U, full, 719U));
    free(full); free(split); app_expression_player_destroy(p);
    puts("layout_partitioned_draw: passed");
}

int main(int argc, char **argv)
{
    playback(); malformed(); layout(argc == 2 ? argv[1] : NULL); decode_catalog();
    return 0;
}
