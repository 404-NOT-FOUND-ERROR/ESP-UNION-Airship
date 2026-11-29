// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stddef.h>
#include "app_audio.h"
#include "app_audio_music.h"
#include "app_audio_roundtrip.h"

/* Adapter calls are worker-only. Transfers report exact samples, including
 * short transfers. TIMEOUT may still carry valid samples; other errors may not.
 * Each transfer is bounded to 40ms. end() mutes, stops DMA and releases owned
 * resources; on failure it retains live handles so cleanup can be retried. */
typedef struct {
    const uint8_t *data;
    size_t bytes, samples, skip;
    uint32_t sample_rate;
} app_audio_track_t;

#define APP_AUDIO_MUSIC_IO_SAMPLES 240U
#define APP_AUDIO_MUSIC_BUFFER_SAMPLES 9600U
#define APP_AUDIO_MUSIC_PREFILL_SAMPLES 7680U
#define APP_AUDIO_MUSIC_LOW_WATER_SAMPLES 4800U

typedef struct {
    app_audio_result_t (*begin)(void *context, bool playback);
    app_audio_result_t (*read)(void *context, int16_t *pcm, size_t count, size_t *done);
    app_audio_result_t (*write)(void *context, const int16_t *pcm, size_t count, size_t *done);
    app_audio_result_t (*end)(void *context);
    bool simulated;
    app_audio_result_t (*begin_rate)(void *context, bool playback, uint32_t sample_rate);
    void *(*buffer_alloc)(void *context, size_t bytes);
    void (*buffer_free)(void *context, void *buffer);
} app_audio_io_t;

typedef struct {
    app_audio_io_t io;
    void *context;
    app_audio_snapshot_t snapshot;
    app_audio_roundtrip_t roundtrip;
    int16_t pcm[APP_AUDIO_CAPACITY_SAMPLES];
    int16_t silence[APP_AUDIO_BLOCK_SAMPLES];
    int16_t *music_pcm;
    int16_t *music_io;
    size_t position;
    size_t track_offset;
    size_t track_skip;
    size_t music_head, music_count;
    size_t music_io_position, music_io_count;
    uint32_t sample_rate;
    app_audio_track_id_t music_id;
    size_t tail_written;
    uint32_t last_progress_ms;
    uint32_t drain_started_ms;
    uint32_t tail_finished_ms;
    bool tail_finished;
    bool chime;
    bool music_started;
    bool music_waiting;
    bool resource_open;
    bool io_paced;
} app_audio_engine_t;

void app_audio_engine_init(app_audio_engine_t *engine, const app_audio_io_t *io, void *context);
app_audio_result_t app_audio_engine_command(app_audio_engine_t *engine, app_audio_action_t action, uint32_t now);
void app_audio_engine_step(app_audio_engine_t *engine, uint32_t now);
app_audio_result_t app_audio_engine_close(app_audio_engine_t *engine);
bool app_audio_engine_active(const app_audio_engine_t *engine);
const app_audio_track_t *app_audio_engine_track(app_audio_track_id_t id);
app_audio_result_t app_audio_engine_music(app_audio_engine_t *, app_audio_track_id_t, uint32_t now);
