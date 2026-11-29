// SPDX-License-Identifier: Apache-2.0
#include "settings_platform.h"
#include "app_audio_voice.h"
#include "app_audio_wake.h"
#include <stdlib.h>

#define SAVE_SETTLE_MS 1000U
struct app_settings {
    settings_os_t *os;
    app_audio_handle_t audio;
    app_settings_snapshot_t snapshot;
    uint32_t edited_ms;
    bool closing;
    app_settings_motion_t motion;
    app_settings_motion_t motion_work;
};

static bool valid(uint8_t volume, uint8_t brightness)
{
    return volume <= 100U && brightness >= APP_SETTINGS_MIN_BRIGHTNESS && brightness <= 100U;
}

static bool audio_idle(app_audio_handle_t audio)
{
    app_audio_snapshot_t local;
    app_audio_voice_snapshot_t voice;
    app_audio_wake_snapshot_t wake;
    if (app_audio_wake_read(audio, &wake) != APP_AUDIO_OK || wake.window ||
        wake.state != APP_AUDIO_WAKE_OFF) return false;
    if (app_audio_read(audio, &local) != APP_AUDIO_OK || local.state != APP_AUDIO_IDLE || local.pending)
        return false;
    if (app_audio_voice_read(audio, &voice) != APP_AUDIO_OK || voice.pending) return false;
    return voice.state < APP_AUDIO_VOICE_LISTENING || voice.state > APP_AUDIO_VOICE_DRAINING;
}

static void worker(void *context)
{
    struct app_settings *s = context;
    uint8_t requested_volume = 255U;
    for (;;) {
        settings_os_lock(s->os);
        const app_settings_snapshot_t current = s->snapshot;
        const uint32_t edited = s->edited_ms;
        const bool closing = s->closing;
        settings_os_unlock(s->os);
        if (closing) return;
        settings_os_lock(s->os);
        s->motion_work=s->motion;
        settings_os_unlock(s->os);
        if (!s->motion_work.saved && s->motion_work.error==APP_SETTINGS_OK &&
            s->motion_work.revision && audio_idle(s->audio)) {
            const bool ok=settings_platform_motion_save(&s->motion_work.profile);
            settings_os_lock(s->os);
            if (s->motion.revision==s->motion_work.revision) {
                s->motion.saved=ok;
                s->motion.error=ok ? APP_SETTINGS_OK : APP_SETTINGS_IO;
            }
            settings_os_unlock(s->os);
        }
        app_settings_result_t error = APP_SETTINGS_OK;
        if (requested_volume != current.volume_percent) {
            if (app_audio_set_volume(s->audio, current.volume_percent) == APP_AUDIO_OK)
                requested_volume = current.volume_percent;
            else error = APP_SETTINGS_IO;
        }
        uint8_t brightness = current.applied_brightness;
        if (brightness != current.brightness_percent) {
            if (settings_platform_brightness(current.brightness_percent)) brightness = current.brightness_percent;
            else error = APP_SETTINGS_IO;
        }
        app_audio_volume_t volume = {0};
        if (app_audio_read_volume(s->audio, &volume) != APP_AUDIO_OK) error = APP_SETTINGS_IO;
        else if (volume.error != APP_AUDIO_OK) { error = APP_SETTINGS_IO; requested_volume = 255U; }
        const bool applied = error == APP_SETTINGS_OK && !volume.pending &&
            volume.applied_percent == current.volume_percent && brightness == current.brightness_percent;
        bool saved = current.saved;
        if (applied && !saved && (uint32_t)(settings_os_now() - edited) >= SAVE_SETTLE_MS && audio_idle(s->audio)) {
            saved = settings_platform_save(current.volume_percent, current.brightness_percent, current.wake_enabled);
            if (!saved) error = APP_SETTINGS_IO;
        }
        settings_os_lock(s->os);
        s->snapshot.applied_volume = volume.applied_percent;
        s->snapshot.applied_brightness = brightness;
        s->snapshot.error = error;
        if (s->snapshot.volume_percent == current.volume_percent &&
            s->snapshot.wake_enabled == current.wake_enabled &&
            s->snapshot.brightness_percent == current.brightness_percent && s->edited_ms == edited) {
            s->snapshot.saved = saved;
            s->snapshot.pending = !applied;
        }
        settings_os_unlock(s->os);
        settings_os_pause();
    }
}

app_settings_result_t app_settings_create(app_audio_handle_t audio, app_settings_handle_t *out)
{
    if (!audio || !out || *out) return APP_SETTINGS_ARGUMENT;
    struct app_settings *s = calloc(1, sizeof(*s));
    if (!s) return APP_SETTINGS_MEMORY;
    s->audio = audio;
    app_motion_profile_default(&s->motion.profile);
    s->motion.saved=settings_platform_motion_load(&s->motion.profile);
    if (!s->motion.saved) {
        app_motion_profile_default(&s->motion.profile);
        s->motion.error=APP_SETTINGS_IO;
    }
    s->snapshot.volume_percent = s->snapshot.brightness_percent = APP_SETTINGS_DEFAULT_PERCENT;
    const bool loaded = settings_platform_load(&s->snapshot.volume_percent, &s->snapshot.brightness_percent,
                                               &s->snapshot.wake_enabled);
    if (!loaded || !valid(s->snapshot.volume_percent, s->snapshot.brightness_percent)) {
        s->snapshot.volume_percent = s->snapshot.brightness_percent = APP_SETTINGS_DEFAULT_PERCENT;
        s->snapshot.error = APP_SETTINGS_IO;
    }
    s->snapshot.pending = true;
    s->snapshot.simulated = settings_platform_simulated();
    s->edited_ms = settings_os_now();
    s->os = settings_os_create();
    if (!s->os) { free(s); return APP_SETTINGS_MEMORY; }
    if (!settings_os_start(s->os, worker, s)) { settings_os_destroy(s->os); free(s); return APP_SETTINGS_MEMORY; }
    *out = s;
    return APP_SETTINGS_OK;
}

app_settings_result_t app_settings_set(app_settings_handle_t s, app_settings_channel_t channel, uint8_t percent)
{
    if (!s || (channel != APP_SETTINGS_VOLUME && channel != APP_SETTINGS_BRIGHTNESS) || percent > 100U ||
        (channel == APP_SETTINGS_BRIGHTNESS && percent < APP_SETTINGS_MIN_BRIGHTNESS)) return APP_SETTINGS_ARGUMENT;
    settings_os_lock(s->os);
    if (s->closing) { settings_os_unlock(s->os); return APP_SETTINGS_ARGUMENT; }
    uint8_t *value = channel == APP_SETTINGS_VOLUME ? &s->snapshot.volume_percent : &s->snapshot.brightness_percent;
    if (*value != percent) {
        *value = percent;
        s->snapshot.saved = false; s->snapshot.pending = true;
        s->edited_ms = settings_os_now();
    }
    settings_os_unlock(s->os);
    return APP_SETTINGS_OK;
}

app_settings_result_t app_settings_read(app_settings_handle_t s, app_settings_snapshot_t *out)
{
    if (!s || !out) return APP_SETTINGS_ARGUMENT;
    settings_os_lock(s->os); *out = s->snapshot; settings_os_unlock(s->os);
    return APP_SETTINGS_OK;
}

app_settings_result_t app_settings_set_wake(app_settings_handle_t s, bool enabled)
{
    if (!s) return APP_SETTINGS_ARGUMENT;
    settings_os_lock(s->os);
    if (s->closing) { settings_os_unlock(s->os); return APP_SETTINGS_ARGUMENT; }
    if (s->snapshot.wake_enabled != enabled) {
        s->snapshot.wake_enabled = enabled;
        s->snapshot.saved = false;
        s->snapshot.pending = true;
        s->edited_ms = settings_os_now();
    }
    settings_os_unlock(s->os);
    return APP_SETTINGS_OK;
}

app_settings_result_t app_settings_destroy(app_settings_handle_t *handle)
{
    if (!handle) return APP_SETTINGS_ARGUMENT;
    struct app_settings *s = *handle;
    if (!s) return APP_SETTINGS_OK;
    settings_os_lock(s->os); s->closing = true; settings_os_unlock(s->os);
    if (!settings_os_join(s->os)) return APP_SETTINGS_TIMEOUT;
    settings_os_destroy(s->os); free(s); *handle = NULL;
    return APP_SETTINGS_OK;
}

app_settings_result_t app_settings_set_motion(app_settings_handle_t s, const app_motion_profile_t *p)
{
    if (!s || !app_motion_profile_valid(p)) return APP_SETTINGS_ARGUMENT;
    settings_os_lock(s->os);
    if (s->closing) { settings_os_unlock(s->os); return APP_SETTINGS_ARGUMENT; }
    s->motion.profile=*p;
    s->motion.saved=false;
    s->motion.error=APP_SETTINGS_OK;
    if (++s->motion.revision==0) ++s->motion.revision;
    settings_os_unlock(s->os);
    return APP_SETTINGS_OK;
}
app_settings_result_t app_settings_read_motion(app_settings_handle_t s, app_settings_motion_t *out)
{
    if (!s || !out) return APP_SETTINGS_ARGUMENT;
    settings_os_lock(s->os); *out=s->motion; settings_os_unlock(s->os);
    return APP_SETTINGS_OK;
}
