// SPDX-License-Identifier: Apache-2.0
#include "app_audio_service.h"
#include "app_audio_music.h"
#include <stdlib.h>

static void worker(void *context)
{
    struct app_audio *s = context;
    for (;;) {
        app_audio_os_lock(s->os);
        const bool closing = s->closing;
        const bool volume_pending = s->volume.pending;
        const uint8_t volume_percent = s->volume.requested_percent;
        const bool voice = s->voice_reserved;
        const bool found = s->has_priority || s->has_pending;
        const app_audio_track_id_t music_id=s->pending_music;
        const app_audio_action_t action = s->has_priority ? s->priority : s->pending;
        s->has_priority = false;
        s->has_pending = false;
        s->in_flight = found;
        app_audio_os_unlock(s->os);
        if (closing) {
            const app_audio_result_t wake_result = app_audio_wake_core_close(&s->wake, &s->engine.io, s->platform);
            const app_audio_result_t voice_result = app_audio_voice_core_cancel(&s->voice);
            const app_audio_result_t result = app_audio_engine_close(&s->engine);
            app_wake_destroy(&s->wake.model);
            app_audio_os_lock(s->os);
            s->cleanup_ok = result == APP_AUDIO_OK && voice_result == APP_AUDIO_OK && wake_result == APP_AUDIO_OK;
            app_audio_os_unlock(s->os);
            return;
        }
        bool io_paced = false;
        if (volume_pending) {
            const app_audio_result_t result = app_audio_platform_set_volume(s->platform, volume_percent);
            app_audio_os_lock(s->os);
            s->volume.error = result;
            if (result == APP_AUDIO_OK) s->volume.applied_percent = volume_percent;
            if (s->volume.requested_percent == volume_percent) s->volume.pending = false;
            app_audio_os_unlock(s->os);
        }
        const bool wake_paced = app_audio_wake_service_step(s,
            !voice && !found && s->engine.snapshot.state == APP_AUDIO_IDLE);
        if ((voice || found) && s->wake.open) {
            /* A failed wake close retains its handles. Do not grant a second
             * user of the codec; publish the failed lease instead. */
            s->engine.snapshot.state = APP_AUDIO_ERROR;
            s->engine.snapshot.error = APP_AUDIO_IO_ERROR;
            app_audio_os_lock(s->os);
            s->voice_reserved = false;
            s->voice_published.state = APP_AUDIO_VOICE_ERROR;
            s->voice_published.error = APP_AUDIO_IO_ERROR;
            app_audio_os_unlock(s->os);
        } else if (voice) io_paced = app_audio_voice_service_step(s, app_audio_os_now());
        else {
            if (found) {
                if (action==APP_AUDIO_MUSIC) (void)app_audio_engine_music(&s->engine,music_id,app_audio_os_now());
                else (void)app_audio_engine_command(&s->engine, action, app_audio_os_now());
            }
            app_audio_engine_step(&s->engine, app_audio_os_now());
            io_paced = s->engine.io_paced;
        }
        if (s->published.state != s->engine.snapshot.state ||
            s->published.generation != s->engine.snapshot.generation)
            app_audio_os_report(&s->engine.snapshot);
        app_audio_os_lock(s->os);
        s->published = s->engine.snapshot;
        s->in_flight = false;
        app_audio_os_unlock(s->os);
        app_audio_os_pause(io_paced || wake_paced);
    }
}

app_audio_result_t app_audio_create(app_audio_handle_t *out)
{
    if (out == NULL || *out != NULL) return APP_AUDIO_INVALID_ARGUMENT;
    struct app_audio *s = calloc(1U, sizeof(*s));
    if (s == NULL) return APP_AUDIO_NO_MEMORY;
    s->os = app_audio_os_create();
    if (s->os == NULL) { free(s); return APP_AUDIO_NO_MEMORY; }
    app_audio_io_t io;
    s->platform = app_audio_platform_create(&io);
    if (s->platform == NULL) { app_audio_os_destroy(s->os); free(s); return APP_AUDIO_NO_MEMORY; }
    app_audio_engine_init(&s->engine, &io, s->platform);
    if (app_opus_create(&s->engine.roundtrip.codec) != APP_OPUS_OK) {
        app_audio_platform_destroy(s->platform);
        app_audio_os_destroy(s->os);
        free(s);
        return APP_AUDIO_NO_MEMORY;
    }
    app_audio_voice_core_init(&s->voice, &io, s->platform, s->engine.roundtrip.codec);
    s->volume = (app_audio_volume_t){.requested_percent=20U, .pending=true};
    s->published = s->engine.snapshot;
    if (!app_audio_os_start(s->os, worker, s)) {
        (void)app_opus_destroy(&s->engine.roundtrip.codec);
        app_audio_platform_destroy(s->platform);
        app_audio_os_destroy(s->os);
        free(s);
        return APP_AUDIO_NO_MEMORY;
    }
    *out = s;
    return APP_AUDIO_OK;
}

static app_audio_result_t post(app_audio_handle_t s, app_audio_action_t action, app_audio_track_id_t music)
{
    if (s == NULL || action < APP_AUDIO_RECORD || action > APP_AUDIO_MUSIC) return APP_AUDIO_INVALID_ARGUMENT;
    app_audio_os_lock(s->os);
    app_audio_result_t result = APP_AUDIO_OK;
    if (s->closing) result = APP_AUDIO_INVALID_STATE;
    else if (s->voice_reserved) result = APP_AUDIO_BUSY;
    else if (action == APP_AUDIO_STOP || action == APP_AUDIO_CLEAR) {
        /* A leave-page STOP cannot downgrade a previously requested CLEAR. */
        if (!s->has_priority || action == APP_AUDIO_CLEAR) s->priority = action;
        s->has_priority = true;
        s->has_pending = false;
    } else if (s->published.state == APP_AUDIO_ERROR) result = APP_AUDIO_INVALID_STATE;
    else if (s->has_priority || s->has_pending || s->in_flight ||
               s->published.state != APP_AUDIO_IDLE) result = APP_AUDIO_BUSY;
    else if ((action == APP_AUDIO_PLAY || action == APP_AUDIO_PLAY_OPUS) && !s->published.ready) result = APP_AUDIO_INVALID_STATE;
    else {
        s->pending_music = music;
        s->pending = action;
        s->has_pending = true;
    }
    if (result == APP_AUDIO_OK) {
        s->wake_window = s->wake_event = false;
        if (++s->wake_generation == 0U) ++s->wake_generation;
    }
    app_audio_os_unlock(s->os);
    return result;
}

app_audio_result_t app_audio_post(app_audio_handle_t s, app_audio_action_t action)
{ return post(s,action,APP_AUDIO_TRACK_CLOUD); }

app_audio_result_t app_audio_play_music(app_audio_handle_t s, app_audio_track_id_t id)
{
    if (id<APP_AUDIO_TRACK_CLOUD || id>=APP_AUDIO_TRACK_COUNT) return APP_AUDIO_INVALID_ARGUMENT;
    return post(s,APP_AUDIO_MUSIC,id);
}

app_audio_result_t app_audio_read(app_audio_handle_t s, app_audio_snapshot_t *out)
{
    if (s == NULL || out == NULL) return APP_AUDIO_INVALID_ARGUMENT;
    app_audio_os_lock(s->os);
    *out = s->published;
    out->pending = s->has_pending || s->has_priority || s->in_flight;
    app_audio_os_unlock(s->os);
    return APP_AUDIO_OK;
}

app_audio_result_t app_audio_set_volume(app_audio_handle_t s, uint8_t percent)
{
    if (!s || percent > 100U) return APP_AUDIO_INVALID_ARGUMENT;
    app_audio_os_lock(s->os);
    const app_audio_result_t result = s->closing ? APP_AUDIO_INVALID_STATE : APP_AUDIO_OK;
    if (result == APP_AUDIO_OK) { s->volume.requested_percent = percent; s->volume.pending = true; }
    app_audio_os_unlock(s->os);
    return result;
}

app_audio_result_t app_audio_read_volume(app_audio_handle_t s, app_audio_volume_t *out)
{
    if (!s || !out) return APP_AUDIO_INVALID_ARGUMENT;
    app_audio_os_lock(s->os); *out = s->volume; app_audio_os_unlock(s->os);
    return APP_AUDIO_OK;
}

app_audio_result_t app_audio_destroy(app_audio_handle_t *handle)
{
    if (handle == NULL) return APP_AUDIO_INVALID_ARGUMENT;
    struct app_audio *s = *handle;
    if (s == NULL) return APP_AUDIO_OK;
    app_audio_os_lock(s->os);
    s->closing = true;
    s->has_pending = false;
    app_audio_os_unlock(s->os);
    if (!app_audio_os_join(s->os)) return APP_AUDIO_TIMEOUT;
    /* The joined worker owns all I/O; retry failed cleanup only after it exits. */
    if (!s->cleanup_ok && (app_audio_wake_core_close(&s->wake, &s->engine.io, s->platform) != APP_AUDIO_OK ||
        app_audio_voice_core_cancel(&s->voice) != APP_AUDIO_OK ||
        app_audio_engine_close(&s->engine) != APP_AUDIO_OK)) return APP_AUDIO_IO_ERROR;
    app_wake_destroy(&s->wake.model);
    (void)app_opus_destroy(&s->engine.roundtrip.codec);
    app_audio_platform_destroy(s->platform);
    app_audio_os_destroy(s->os);
    free(s);
    *handle = NULL;
    return APP_AUDIO_OK;
}
