// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "app_audio.h"
#include "app_audio_opus.h"

typedef struct {
    app_opus_handle_t codec; /* Borrowed from the audio owner. */
    app_opus_packet_t packet;
    int16_t block[APP_AUDIO_BLOCK_SAMPLES];
    size_t count;
    size_t position;
    size_t source_position;
    size_t skip;
    uint32_t generation;
    bool finished;
    bool packet_pending;
} app_audio_roundtrip_t;

app_audio_result_t app_audio_roundtrip_begin(app_audio_roundtrip_t *stream, uint32_t generation);
app_audio_result_t app_audio_roundtrip_next(app_audio_roundtrip_t *stream, const int16_t *source,
                                         size_t source_count, size_t remaining);
app_audio_result_t app_audio_roundtrip_drain(app_audio_roundtrip_t *stream, const int16_t *source,
                                          size_t source_count);
void app_audio_roundtrip_snapshot(app_audio_roundtrip_t *stream, app_audio_snapshot_t *snapshot);
void app_audio_roundtrip_cancel(app_audio_roundtrip_t *stream);
