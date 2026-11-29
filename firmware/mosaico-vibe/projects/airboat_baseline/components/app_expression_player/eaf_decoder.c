/*
 * SPDX-FileCopyrightText: 2025-2026 Espressif Systems (Shanghai) CO LTD
 * SPDX-License-Identifier: Apache-2.0
 *
 * Bounded port of esp_emote_gfx 2.1.0 gfx_eaf_dec.c's indexed/RLE path.
 * See SOURCE.md for original hash, retained format and port changes.
 */
#include "eaf_decoder.h"
#include <stdlib.h>
#include <string.h>

#define EAF_MAX_FRAMES 256U
#define EAF_MAX_DIMENSION 360U
#define EAF_MAX_BYTES (4U * 1024U * 1024U)

struct eaf_decoder {
    const uint8_t *data;
    size_t bytes;
    size_t payload_start;
    size_t pixel_capacity;
    uint8_t *pixels;
    uint16_t image_entries[EAF_MAX_FRAMES];
    uint16_t colors[256];
    uint8_t opaque[256];
    eaf_info_t info;
    bool ready;
};

typedef struct {
    const uint8_t *header;
    const uint8_t *palette;
    const uint8_t *blocks_data;
    size_t bytes;
    uint16_t width;
    uint16_t height;
    uint16_t blocks;
    uint16_t block_height;
} frame_header_t;

static uint16_t le16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | (uint16_t)p[1] << 8);
}

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 |
           (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static bool image_header(const uint8_t *data, size_t bytes, frame_header_t *out)
{
    if (bytes < 18U || memcmp(data, "_S", 2U) != 0 || data[9] != 8U) return false;
    const uint16_t width = le16(data + 10U);
    const uint16_t height = le16(data + 12U);
    const uint16_t blocks = le16(data + 14U);
    const uint16_t block_height = le16(data + 16U);
    if (width == 0U || height == 0U || width > EAF_MAX_DIMENSION || height > EAF_MAX_DIMENSION ||
        blocks == 0U || blocks > EAF_MAX_DIMENSION || block_height == 0U || block_height > EAF_MAX_DIMENSION ||
        (size_t)blocks * block_height < height || (size_t)(blocks - 1U) * block_height >= height) return false;
    size_t offset = 18U + (size_t)blocks * 4U + 1024U;
    if (offset > bytes) return false;
    *out = (frame_header_t) {
        .header = data, .palette = data + 18U + (size_t)blocks * 4U,
        .blocks_data = data + offset, .bytes = bytes, .width = width,
        .height = height, .blocks = blocks, .block_height = block_height,
    };
    for (unsigned block = 0U; block < blocks; ++block) {
        const size_t length = le32(data + 18U + (size_t)block * 4U);
        if (length < 3U || length > bytes - offset || data[offset] != 0U) return false;
        offset += length;
    }
    return offset == bytes;
}

eaf_decoder_handle_t eaf_decoder_create(size_t pixel_capacity)
{
    if (pixel_capacity == 0U || pixel_capacity > EAF_MAX_DIMENSION * EAF_MAX_DIMENSION) return NULL;
    struct eaf_decoder *decoder = calloc(1U, sizeof(*decoder));
    if (decoder == NULL) return NULL;
    decoder->pixels = malloc(pixel_capacity);
    if (decoder->pixels == NULL) { free(decoder); return NULL; }
    decoder->pixel_capacity = pixel_capacity;
    return decoder;
}

void eaf_decoder_destroy(eaf_decoder_handle_t decoder)
{
    if (decoder == NULL) return;
    free(decoder->pixels);
    free(decoder);
}

bool eaf_decoder_open(eaf_decoder_handle_t decoder, const uint8_t *data, size_t bytes)
{
    if (decoder == NULL) return false;
    decoder->ready = false;
    memset(&decoder->info, 0, sizeof(decoder->info));
    if (data == NULL || bytes < 16U || bytes > EAF_MAX_BYTES ||
        memcmp(data, "\x89" "EAF", 4U) != 0 || le32(data + 12U) != bytes - 16U) return false;
    const uint32_t count = le32(data + 4U);
    if (count == 0U || count > EAF_MAX_FRAMES || (size_t)count * 8U > bytes - 16U) return false;
    const size_t start = 16U + (size_t)count * 8U;
    uint32_t sum = 0U;
    for (size_t i = 16U; i < bytes; ++i) sum += data[i];
    if (sum != le32(data + 8U)) return false;
    for (uint16_t i = 0U; i < count; ++i) {
        const uint8_t *entry = data + 16U + (size_t)i * 8U;
        const size_t length = le32(entry);
        const size_t offset = le32(entry + 4U);
        if (length < 4U || offset > bytes - start || length > bytes - start - offset) return false;
        for (unsigned previous = 0U; previous < i; ++previous) {
            const uint8_t *other = data + 16U + (size_t)previous * 8U;
            const size_t other_length = le32(other);
            const size_t other_offset = le32(other + 4U);
            if (offset < other_offset + other_length && other_offset < offset + length &&
                (offset != other_offset || length != other_length)) return false;
        }
        const uint8_t *frame = data + start + offset;
        if (frame[0] != 'Z' || frame[1] != 'Z') return false;
        if (memcmp(frame + 2U, "_C", 2U) == 0) {
            ++decoder->info.metadata_frames;
            continue;
        }
        frame_header_t header;
        if (!image_header(frame + 2U, length - 2U, &header) ||
            (size_t)header.width * header.height > decoder->pixel_capacity) return false;
        if (decoder->info.frames == 0U) {
            decoder->info.width = header.width;
            decoder->info.height = header.height;
        } else if (header.width != decoder->info.width || header.height != decoder->info.height) return false;
        decoder->image_entries[decoder->info.frames++] = i;
    }
    if (decoder->info.frames == 0U) return false;
    decoder->data = data;
    decoder->bytes = bytes;
    decoder->payload_start = start;
    decoder->ready = true;
    return true;
}

bool eaf_decoder_info(eaf_decoder_handle_t decoder, eaf_info_t *info)
{
    if (decoder == NULL || info == NULL || !decoder->ready) return false;
    *info = decoder->info;
    return true;
}

bool eaf_decoder_frame(eaf_decoder_handle_t decoder, uint16_t frame, eaf_frame_t *out)
{
    if (decoder == NULL || out == NULL || !decoder->ready || frame >= decoder->info.frames) return false;
    const uint8_t *entry = decoder->data + 16U + (size_t)decoder->image_entries[frame] * 8U;
    const uint8_t *raw = decoder->data + decoder->payload_start + le32(entry + 4U) + 2U;
    frame_header_t header;
    if (!image_header(raw, le32(entry) - 2U, &header)) return false;
    const uint8_t *block_data = header.blocks_data;
    for (unsigned block = 0U; block < header.blocks; ++block) {
        const size_t length = le32(raw + 18U + (size_t)block * 4U);
        const size_t y0 = (size_t)block * header.block_height;
        const size_t rows = header.height - y0 < header.block_height ? header.height - y0 : header.block_height;
        const size_t valid = (size_t)header.width * rows;
        const size_t capacity = (size_t)header.width * header.block_height;
        size_t decoded = 0U;
        if ((length - 1U) % 2U != 0U) return false;
        /* Reuse the original count/value RLE path, with exact pair and block bounds. */
        for (size_t at = 1U; at < length; at += 2U) {
            const size_t count = block_data[at];
            if (count == 0U || count > capacity - decoded) return false;
            if (decoded < valid) {
                const size_t visible = count < valid - decoded ? count : valid - decoded;
                memset(decoder->pixels + y0 * header.width + decoded, block_data[at + 1U], visible);
            }
            decoded += count;
        }
        if (decoded != valid && decoded != capacity) return false;
        block_data += length;
    }
    for (unsigned i = 0U; i < 256U; ++i) {
        const uint8_t *color = header.palette + (size_t)i * 4U;
        decoder->opaque[i] = (uint8_t)((color[0] | color[1] | color[2] | color[3]) != 0U);
        decoder->colors[i] = (uint16_t)(((color[2] & 0xf8U) << 8) |
                                      ((color[1] & 0xfcU) << 3) | ((color[0] & 0xf8U) >> 3));
    }
    *out = (eaf_frame_t) {
        .indices = decoder->pixels, .colors = decoder->colors, .opaque = decoder->opaque,
        .width = header.width, .height = header.height,
    };
    return true;
}
