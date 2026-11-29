// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "app_audio_engine.h"
#include "app_audio_wake.h"
#include "app_wake.h"
typedef struct {
    app_wake_handle_t model;
    app_audio_wake_snapshot_t snapshot;
    int16_t pcm[APP_WAKE_SAMPLES];
    size_t filled;
    uint32_t generation, last_progress_ms;
    bool open;
} app_audio_wake_core_t;
/* Worker-only bounded I/O; snapshot is published separately under the mailbox. */
app_audio_result_t app_audio_wake_core_close(app_audio_wake_core_t *s, const app_audio_io_t *io, void *ctx);
bool app_audio_wake_core_step(app_audio_wake_core_t *s, const app_audio_io_t *io, void *ctx,
                              uint32_t generation, uint32_t now);
