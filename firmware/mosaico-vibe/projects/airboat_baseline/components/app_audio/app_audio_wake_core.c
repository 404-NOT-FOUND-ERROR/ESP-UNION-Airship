// SPDX-License-Identifier: Apache-2.0
#include "app_audio_wake_core.h"

#define WAKE_NO_PROGRESS_MS 250U
app_audio_result_t app_audio_wake_core_close(app_audio_wake_core_t *s, const app_audio_io_t *io, void *ctx)
{
    const app_audio_result_t result = s->open ? io->end(ctx) : APP_AUDIO_OK;
    if (result == APP_AUDIO_OK) { s->open = false; s->filled = 0U; }
    else { s->snapshot.state = APP_AUDIO_WAKE_ERROR; s->snapshot.error = result; }
    return result;
}
static bool fail(app_audio_wake_core_t *s, const app_audio_io_t *io, void *ctx, app_audio_result_t error)
{
    s->snapshot.state = APP_AUDIO_WAKE_ERROR;
    s->snapshot.error = error;
    (void)app_audio_wake_core_close(s, io, ctx);
    return false;
}
bool app_audio_wake_core_step(app_audio_wake_core_t *s, const app_audio_io_t *io, void *ctx,
                              uint32_t generation, uint32_t now)
{
    if (s->generation != generation) {
        if (app_audio_wake_core_close(s, io, ctx) != APP_AUDIO_OK) return false;
        s->generation = generation;
        s->snapshot.generation = generation;
        s->snapshot.state = APP_AUDIO_WAKE_STARTING;
        s->snapshot.error = APP_AUDIO_OK;
        const bool ready = s->model ? app_wake_reset(s->model) : app_wake_create(&s->model);
        if (!ready) return fail(s, io, ctx, APP_AUDIO_NO_MEMORY);
        s->open = true; /* Partial begin failures still require end(). */
        const app_audio_result_t result = io->begin_rate ?
            io->begin_rate(ctx, false, APP_WAKE_SAMPLE_RATE) : io->begin(ctx, false);
        if (result != APP_AUDIO_OK) return fail(s, io, ctx, result);
        s->last_progress_ms = now;
        s->snapshot.state = APP_AUDIO_WAKE_LISTENING;
    }
    if (s->snapshot.state != APP_AUDIO_WAKE_LISTENING) return false;
    const size_t requested = APP_WAKE_SAMPLES - s->filled;
    size_t done = 0U;
    const app_audio_result_t result = io->read(ctx, s->pcm + s->filled, requested, &done);
    if (done > requested || (result != APP_AUDIO_OK && result != APP_AUDIO_TIMEOUT))
        return fail(s, io, ctx, APP_AUDIO_IO_ERROR);
    if (done < requested) ++s->snapshot.short_reads;
    s->filled += done;
    if (done) s->last_progress_ms = now;
    else if ((uint32_t)(now - s->last_progress_ms) >= WAKE_NO_PROGRESS_MS)
        return fail(s, io, ctx, APP_AUDIO_TIMEOUT);
    if (s->filled == APP_WAKE_SAMPLES) {
        uint32_t us = 0U;
        const int matched = app_wake_detect(s->model, s->pcm, s->filled, &us);
        ++s->snapshot.frames;
        if (us > s->snapshot.max_detect_us) s->snapshot.max_detect_us = us;
        s->filled = 0U;
        if (matched < 0) return fail(s, io, ctx, APP_AUDIO_IO_ERROR);
        if (matched > 0) {
            /* Publish only after capture has closed. One match per window. */
            if (app_audio_wake_core_close(s, io, ctx) != APP_AUDIO_OK) return false;
            ++s->snapshot.detections;
            s->snapshot.detected_ms = now;
            s->snapshot.state = APP_AUDIO_WAKE_DETECTED;
        }
    }
    return done > 0U;
}
