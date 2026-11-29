// SPDX-License-Identifier: Apache-2.0
#include "app_audio_wake.h"
#include "app_audio_voice.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <windows.h>
static app_audio_wake_snapshot_t wake;
static app_audio_voice_snapshot_t voice;
static app_audio_snapshot_t local;
static char fixture[1024];
static void token(unsigned n)
{ FILE *f = fopen(fixture, "wb"); assert(f); fprintf(f, "%u\n", n); assert(fclose(f) == 0); }
static void wait_wake(app_audio_handle_t s, app_audio_wake_state_t state)
{
    for (unsigned i=0U; i<150U; ++i) {
        assert(app_audio_wake_read(s, &wake) == APP_AUDIO_OK);
        assert(wake.error == APP_AUDIO_OK);
        if (wake.state == state) return;
        Sleep(10U);
    }
    assert(0 && "wake state deadline");
}
int main(void)
{
    const char *settings = getenv("AIRBOAT_SETTINGS_FILE"); assert(settings);
    assert(snprintf(fixture, sizeof(fixture), "%s.wake", settings) > 0);
    assert(_putenv_s("AIRBOAT_WAKE_FIXTURE_FILE", fixture) == 0); token(1U);
    app_audio_handle_t s = NULL; assert(app_audio_create(&s) == APP_AUDIO_OK);
    assert(app_audio_wake_set_window(s, true) == APP_AUDIO_OK);
    wait_wake(s, APP_AUDIO_WAKE_LISTENING); Sleep(100U);
    app_audio_wake_event_t event;
    assert(app_audio_wake_take(s, &event) == APP_AUDIO_EMPTY); /* No real microphone in PC. */
    token(2U); wait_wake(s, APP_AUDIO_WAKE_DETECTED);
    assert(app_audio_wake_take(s, &event) == APP_AUDIO_OK && event.generation == wake.generation);
    assert(app_audio_wake_take(s, &event) == APP_AUDIO_EMPTY);
    assert(app_audio_voice_prepare(s, 1U) == APP_AUDIO_OK);
    for (unsigned i=0; i<100U; ++i) {
        assert(app_audio_voice_read(s, &voice) == APP_AUDIO_OK);
        if (voice.state == APP_AUDIO_VOICE_LISTENING) break;
        Sleep(10U);
    }
    assert(voice.state == APP_AUDIO_VOICE_LISTENING && voice.error == APP_AUDIO_OK);
    assert(app_audio_voice_cancel(s, 1U) == APP_AUDIO_OK);
    Sleep(120U);
    assert(app_audio_wake_set_window(s, true) == APP_AUDIO_OK); wait_wake(s, APP_AUDIO_WAKE_LISTENING);
    const uint32_t old = wake.generation;
    token(3U); wait_wake(s, APP_AUDIO_WAKE_DETECTED);
    assert(app_audio_wake_set_window(s, false) == APP_AUDIO_OK);
    assert(app_audio_wake_take(s, &event) == APP_AUDIO_EMPTY); /* Navigate cancels queued match. */
    wait_wake(s, APP_AUDIO_WAKE_OFF);
    assert(app_audio_wake_set_window(s, true) == APP_AUDIO_OK); wait_wake(s, APP_AUDIO_WAKE_LISTENING);
    assert(wake.generation != old);
    assert(app_audio_post(s, APP_AUDIO_RECORD) == APP_AUDIO_OK);
    Sleep(100U); assert(app_audio_read(s, &local) == APP_AUDIO_OK);
    assert(local.state == APP_AUDIO_RECORDING && local.error == APP_AUDIO_OK);
    assert(app_audio_post(s, APP_AUDIO_STOP) == APP_AUDIO_OK); Sleep(120U);
    assert(app_audio_wake_set_window(s, true) == APP_AUDIO_OK); wait_wake(s, APP_AUDIO_WAKE_LISTENING);
    assert(app_audio_voice_prepare(s, 2U) == APP_AUDIO_OK); /* Tap while wake read is in flight. */
    Sleep(120U); assert(app_audio_voice_read(s, &voice) == APP_AUDIO_OK);
    assert(voice.state == APP_AUDIO_VOICE_LISTENING && voice.error == APP_AUDIO_OK);
    assert(app_audio_voice_cancel(s, 2U) == APP_AUDIO_OK); Sleep(100U);
    for (unsigned i=0; i<10U; ++i) {
        assert(app_audio_wake_set_window(s, true) == APP_AUDIO_OK); Sleep(1U);
        assert(app_audio_wake_set_window(s, false) == APP_AUDIO_OK);
    }
    assert(app_audio_destroy(&s) == APP_AUDIO_OK && !s);
    assert(remove(fixture) == 0);
    _putenv_s("AIRBOAT_WAKE_FIXTURE_FILE", "");
    puts("wake service: event fixture, single take, voice handoff, cancel/rearm, queued-event invalidation, local priority, tap preemption, rapid navigation and active teardown passed");
}
