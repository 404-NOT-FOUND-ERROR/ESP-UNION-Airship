// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "app_audio_engine.h"
#include "app_audio_voice.h"

/* Worker-only core. The service mailbox serializes cross-task packet copies. */
typedef struct {
    app_audio_io_t io;
    void *context;
    app_opus_handle_t codec; /* Shared exclusively with local loopback. */
    app_audio_voice_snapshot_t snapshot;
    app_opus_snapshot_t codec_snapshot;
    app_opus_packet_t packet;
    int16_t block[APP_AUDIO_BLOCK_SAMPLES];
    int16_t silence[APP_AUDIO_BLOCK_SAMPLES];
    size_t count, position, tail_written;
    uint32_t last_progress_ms, drain_started_ms, tail_finished_ms;
    uint32_t reply_started_ms, first_buffered_ms, frame_ms;
    bool buffering, playback_started, prefill_clock_started;
    bool resource_open, tail_finished, packet_ready;
    bool io_paced; /* This step attempted an I2S read/write, outside all locks. */
} app_audio_voice_core_t;

void app_audio_voice_core_init(app_audio_voice_core_t *s, const app_audio_io_t *io,
                              void *context, app_opus_handle_t codec);
app_audio_result_t app_audio_voice_core_start(app_audio_voice_core_t *s, uint32_t generation,
                                            app_opus_format_t format, uint32_t now);
app_audio_result_t app_audio_voice_core_receive(app_audio_voice_core_t *s, uint32_t generation,
                                              app_opus_format_t format, uint32_t now);
app_audio_result_t app_audio_voice_core_set_downstream(app_audio_voice_core_t *s,
                                                      app_opus_format_t format);
void app_audio_voice_core_finish(app_audio_voice_core_t *s);
app_audio_result_t app_audio_voice_core_reply(app_audio_voice_core_t *s, bool end, uint32_t now);
app_audio_result_t app_audio_voice_core_push(app_audio_voice_core_t *s, const app_opus_packet_t *packet);
void app_audio_voice_core_step(app_audio_voice_core_t *s, uint32_t now);
app_audio_result_t app_audio_voice_core_cancel(app_audio_voice_core_t *s);
void app_audio_voice_core_error(app_audio_voice_core_t *s, app_audio_result_t error);
bool app_audio_voice_core_active(const app_audio_voice_core_t *s);
