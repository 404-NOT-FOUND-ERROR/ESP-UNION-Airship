// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct eaf_decoder *eaf_decoder_handle_t;
typedef struct {
    uint16_t width;
    uint16_t height;
    uint16_t frames;
    uint16_t metadata_frames;
} eaf_info_t;
typedef struct {
    const uint8_t *indices;
    const uint16_t *colors;
    const uint8_t *opaque;
    uint16_t width;
    uint16_t height;
} eaf_frame_t;

eaf_decoder_handle_t eaf_decoder_create(size_t pixel_capacity);
void eaf_decoder_destroy(eaf_decoder_handle_t decoder);
bool eaf_decoder_open(eaf_decoder_handle_t decoder, const uint8_t *data, size_t bytes);
bool eaf_decoder_info(eaf_decoder_handle_t decoder, eaf_info_t *info);
bool eaf_decoder_frame(eaf_decoder_handle_t decoder, uint16_t frame, eaf_frame_t *out);
