// SPDX-License-Identifier: Apache-2.0
#include "app_audio_service.h"

app_audio_result_t app_audio_wake_set_window(app_audio_handle_t s, bool open)
{
    if (!s) return APP_AUDIO_INVALID_ARGUMENT;
    app_audio_os_lock(s->os);
    const app_audio_result_t result = s->closing ? APP_AUDIO_INVALID_STATE : APP_AUDIO_OK;
    if (result == APP_AUDIO_OK && s->wake_window != open) {
        s->wake_window = open;
        if (++s->wake_generation == 0U) ++s->wake_generation;
        s->wake_event = false;
    }
    app_audio_os_unlock(s->os);
    return result;
}
app_audio_result_t app_audio_wake_read(app_audio_handle_t s, app_audio_wake_snapshot_t *out)
{
    if (!s || !out) return APP_AUDIO_INVALID_ARGUMENT;
    app_audio_os_lock(s->os);
    *out = s->wake_published;
    out->window = s->wake_window;
    out->event_pending = s->wake_event;
    app_audio_os_unlock(s->os);
    return APP_AUDIO_OK;
}
app_audio_result_t app_audio_wake_take(app_audio_handle_t s, app_audio_wake_event_t *out)
{
    if (!s || !out) return APP_AUDIO_INVALID_ARGUMENT;
    app_audio_os_lock(s->os);
    app_audio_result_t result = APP_AUDIO_EMPTY;
    if (!s->closing && s->wake_window && s->wake_event &&
        s->wake_published.generation == s->wake_generation) {
        *out = (app_audio_wake_event_t){s->wake_generation, s->wake_published.detected_ms};
        s->wake_event = false;
        result = APP_AUDIO_OK;
    }
    app_audio_os_unlock(s->os);
    return result;
}

bool app_audio_wake_service_step(struct app_audio *s, bool available)
{
    app_audio_os_lock(s->os);
    const uint32_t generation = s->wake_generation;
    const bool window = available && s->wake_window && !s->voice_reserved &&
        !s->has_pending && !s->has_priority && !s->closing;
    app_audio_os_unlock(s->os);
    bool paced = false;
    if (window) paced = app_audio_wake_core_step(&s->wake, &s->engine.io, s->platform,
                                               generation, app_audio_os_now());
    else if (app_audio_wake_core_close(&s->wake, &s->engine.io, s->platform) == APP_AUDIO_OK)
        s->wake.snapshot.state = APP_AUDIO_WAKE_OFF;
    app_audio_os_lock(s->os);
    const bool new_event = s->wake.snapshot.state == APP_AUDIO_WAKE_DETECTED &&
        s->wake_published.detections != s->wake.snapshot.detections;
    const bool changed = new_event || s->wake.snapshot.state != s->wake_published.state;
    if (new_event) s->wake.snapshot.detected_ms = app_audio_os_now();
    s->wake_published = s->wake.snapshot;
    s->wake_published.simulated = s->engine.io.simulated;
    if (new_event && s->wake_generation == generation && s->wake_window &&
        !s->voice_reserved && !s->has_pending && !s->has_priority && !s->closing)
        s->wake_event = true;
    app_audio_os_unlock(s->os);
    if (changed) app_audio_os_report_wake(&s->wake.snapshot);
    return paced;
}
