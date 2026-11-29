// SPDX-License-Identifier: Apache-2.0
#include "app_settings.h"
#include <windows.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
static app_settings_snapshot_t snapshot;
static void wait_applied(app_settings_handle_t s,uint8_t v,uint8_t b,bool saved)
{
    for(unsigned i=0;i<300U;++i) {
        assert(app_settings_read(s,&snapshot)==APP_SETTINGS_OK);
        assert(snapshot.error==APP_SETTINGS_OK && snapshot.simulated);
        if(!snapshot.pending && snapshot.applied_volume==v && snapshot.applied_brightness==b && (!saved || snapshot.saved))return;
        Sleep(10U);
    }
    assert(0 && "settings did not apply/save");
}
int main(void)
{
    const char *file=getenv("AIRBOAT_SETTINGS_FILE");
    assert(file && "set an explicit test fixture path");
    FILE *initial=fopen(file,"wb");assert(initial);fputs("20 20\n",initial);assert(fclose(initial)==0);
    app_audio_handle_t audio=NULL;app_settings_handle_t settings=NULL;
    assert(app_audio_create(&audio)==APP_AUDIO_OK);
    assert(app_settings_create(audio,&settings)==APP_SETTINGS_OK);
    wait_applied(settings,20U,20U,true);
    assert(!snapshot.wake_enabled); /* Legacy two-column fixture defaults off. */
    assert(app_settings_set_wake(settings,true)==APP_SETTINGS_OK);
    Sleep(1200U);
    assert(app_settings_read(settings,&snapshot)==APP_SETTINGS_OK && snapshot.saved && snapshot.wake_enabled);
    assert(app_settings_set(settings,APP_SETTINGS_BRIGHTNESS,0U)==APP_SETTINGS_ARGUMENT);
    assert(app_settings_set(settings,APP_SETTINGS_VOLUME,101U)==APP_SETTINGS_ARGUMENT);
    assert(app_settings_set(settings,APP_SETTINGS_VOLUME,0U)==APP_SETTINGS_OK);
    assert(app_settings_set(settings,APP_SETTINGS_BRIGHTNESS,5U)==APP_SETTINGS_OK);
    wait_applied(settings,0U,5U,true);
    for(unsigned i=1U;i<40U;++i)assert(app_settings_set(settings,APP_SETTINGS_VOLUME,(uint8_t)i)==APP_SETTINGS_OK);
    assert(app_settings_set(settings,APP_SETTINGS_VOLUME,33U)==APP_SETTINGS_OK);
    assert(app_settings_set(settings,APP_SETTINGS_BRIGHTNESS,44U)==APP_SETTINGS_OK);
    wait_applied(settings,33U,44U,true);
    assert(app_settings_destroy(&settings)==APP_SETTINGS_OK);
    assert(app_settings_create(audio,&settings)==APP_SETTINGS_OK);
    wait_applied(settings,33U,44U,true);
    assert(app_audio_post(audio,APP_AUDIO_RECORD)==APP_AUDIO_OK);Sleep(80U);
    assert(snapshot.wake_enabled);
    assert(app_settings_set_wake(settings,false)==APP_SETTINGS_OK);
    assert(app_settings_set(settings,APP_SETTINGS_VOLUME,20U)==APP_SETTINGS_OK);
    assert(app_settings_set(settings,APP_SETTINGS_BRIGHTNESS,20U)==APP_SETTINGS_OK);
    wait_applied(settings,20U,20U,false);Sleep(1100U);
    assert(app_settings_read(settings,&snapshot)==APP_SETTINGS_OK && !snapshot.saved);
    assert(app_audio_post(audio,APP_AUDIO_STOP)==APP_AUDIO_OK);
    wait_applied(settings,20U,20U,true);
    assert(app_settings_destroy(&settings)==APP_SETTINGS_OK);
    assert(app_audio_destroy(&audio)==APP_AUDIO_OK);
    puts("settings: default 20/20, volume mute, brightness floor, range validation, coalesced edits, restart persistence, quiet-only save, teardown passed");
}
