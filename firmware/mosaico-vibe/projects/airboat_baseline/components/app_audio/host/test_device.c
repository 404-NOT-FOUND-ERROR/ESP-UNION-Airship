// SPDX-License-Identifier: Apache-2.0
#include "ui_device.h"
#include <assert.h>
#include <stdio.h>
static app_settings_snapshot_t settings={.volume_percent=20,.brightness_percent=20};
static app_audio_snapshot_t audio;
static unsigned plays,stops;
static app_audio_track_id_t last_track;
static bool body_enabled=true,body_can=true,body_ready=true;
static bool busy;
static bool body_performing;
bool ui_body_control_performing(const ui_body_control_t *v)
{assert(v);return body_performing;}
app_audio_result_t app_audio_play_music(app_audio_handle_t s,app_audio_track_id_t id)
{ assert(s);if(busy)return APP_AUDIO_BUSY;++plays;last_track=id;return APP_AUDIO_OK; }
bool ui_body_control_can_enable(ui_body_control_t *v)
{ assert(v);return body_can; }
bool ui_body_control_actions_enabled(const ui_body_control_t *v)
{ assert(v);return body_enabled; }
bool ui_body_control_actions_active(const ui_body_control_t *v)
{ assert(v);return body_enabled && body_ready; }
bool ui_body_control_set_actions(ui_body_control_t *v,bool enabled,bool prepare)
{ assert(v);body_enabled=enabled;if(prepare)body_ready=false;if(!enabled)body_ready=false;return true; }
app_settings_result_t app_settings_read(app_settings_handle_t s,app_settings_snapshot_t *out)
{ assert(s);*out=settings;return APP_SETTINGS_OK; }
app_settings_result_t app_settings_set(app_settings_handle_t s,app_settings_channel_t channel,uint8_t value)
{ assert(s);if(channel==APP_SETTINGS_VOLUME)settings.volume_percent=value;else settings.brightness_percent=value;return APP_SETTINGS_OK; }
app_settings_result_t app_settings_set_wake(app_settings_handle_t s,bool enabled)
{ assert(s);settings.wake_enabled=enabled;return APP_SETTINGS_OK; }
app_audio_result_t app_audio_post(app_audio_handle_t s,app_audio_action_t action)
{ assert(s);if(busy)return APP_AUDIO_BUSY;if(action==APP_AUDIO_MUSIC)++plays;else {assert(action==APP_AUDIO_STOP);++stops;}return APP_AUDIO_OK; }
app_audio_result_t app_audio_read(app_audio_handle_t s,app_audio_snapshot_t *out)
{ assert(s);*out=audio;return APP_AUDIO_OK; }
int main(void)
{
    ui_device_t s={.settings=(void *)1,.audio=(void *)1,.body=(void *)1};
    app_xiaozhi_snapshot_t chat={.voice_state=APP_XIAOZHI_VOICE_THINKING,.voice_generation=7};
    app_voice_device_request_t request={.operation=APP_VOICE_DEVICE_VOLUME,.value=30,.generation=7};
    assert(ui_device_tick(&s,&chat,true,100)==UI_DEVICE_NONE);
    assert(ui_device_apply(&s,&request).ok && settings.volume_percent==30);
    request.relative=true;request.value=-100;
    assert(ui_device_apply(&s,&request).ok && !settings.volume_percent);
    request.operation=APP_VOICE_DEVICE_BRIGHTNESS;
    assert(ui_device_apply(&s,&request).ok && settings.brightness_percent==5);
    request.value=100;
    assert(ui_device_apply(&s,&request).ok && settings.brightness_percent==100);
    request.operation=APP_VOICE_DEVICE_WAKE;request.relative=false;request.value=0;
    assert(ui_device_apply(&s,&request).ok && !settings.wake_enabled);
    request.operation=APP_VOICE_DEVICE_CAMERA;
    assert(ui_device_apply(&s,&request).ok);
    chat.voice_state=APP_XIAOZHI_VOICE_DRAINING;
    assert(ui_device_tick(&s,&chat,true,200)==UI_DEVICE_NONE && s.pending);
    chat.voice_state=APP_XIAOZHI_VOICE_COMPLETE;
    assert(ui_device_tick(&s,&chat,true,210)==UI_DEVICE_CAMERA && !s.pending);
    chat.voice_state=APP_XIAOZHI_VOICE_THINKING;
    (void)ui_device_tick(&s,&chat,true,220);
    assert(ui_device_apply(&s,&request).ok);
    chat.voice_state=APP_XIAOZHI_VOICE_CANCELLED;
    assert(ui_device_tick(&s,&chat,true,230)==UI_DEVICE_NONE && !s.pending);
    chat.voice_state=APP_XIAOZHI_VOICE_THINKING;
    (void)ui_device_tick(&s,&chat,true,240);
    assert(ui_device_apply(&s,&request).ok);
    ++chat.voice_generation;
    assert(ui_device_tick(&s,&chat,true,250)==UI_DEVICE_NONE && !s.pending);
    request.generation=8;request.operation=APP_VOICE_DEVICE_MUSIC;request.value=APP_AUDIO_TRACK_IMPERIAL;
    assert(ui_device_apply(&s,&request).ok && !plays);
    chat.voice_state=APP_XIAOZHI_VOICE_COMPLETE;busy=true;
    (void)ui_device_tick(&s,&chat,true,300);assert(s.pending && !plays);
    busy=false;(void)ui_device_tick(&s,&chat,true,310);assert(plays==1 && s.music && last_track==APP_AUDIO_TRACK_IMPERIAL);
    audio=(app_audio_snapshot_t){.state=APP_AUDIO_PLAYING,.local_music=true,.music_id=APP_AUDIO_TRACK_IMPERIAL,.progress_ms=7000};
    (void)ui_device_tick(&s,&chat,true,320);assert(s.music_started);
    audio.state=APP_AUDIO_IDLE;
    assert(ui_device_tick(&s,&chat,true,330)==UI_DEVICE_LISTEN && !ui_device_busy(&s));
    chat.voice_state=APP_XIAOZHI_VOICE_THINKING;
    (void)ui_device_tick(&s,&chat,true,340);assert(ui_device_apply(&s,&request).ok);
    chat.voice_state=APP_XIAOZHI_VOICE_COMPLETE;
    (void)ui_device_tick(&s,&chat,true,350);assert(plays==2 && s.music);
    audio.state=APP_AUDIO_PLAYING;
    (void)ui_device_tick(&s,&chat,true,360);assert(s.music_started);
    assert(ui_device_stop(&s) && stops==1 && !ui_device_busy(&s));
    chat.voice_state=APP_XIAOZHI_VOICE_THINKING;
    (void)ui_device_tick(&s,&chat,true,370);assert(ui_device_apply(&s,&request).ok);
    (void)ui_device_tick(&s,&chat,false,380);assert(!s.pending && plays==2);
    assert(!ui_device_apply(&s,&request).ok);
    request.operation=APP_VOICE_DEVICE_ACTIONS;request.generation=9;request.value=1;
    chat.voice_state=APP_XIAOZHI_VOICE_THINKING;chat.voice_generation=9;
    (void)ui_device_tick(&s,&chat,true,350);
    body_enabled=false;body_ready=false;
    body_can=false;assert(!ui_device_apply(&s,&request).ok);
    body_can=true;
    app_voice_device_reply_t action=ui_device_apply(&s,&request);
    assert(!action.ok && action.pending && body_enabled);
    body_ready=true;
    action=ui_device_apply(&s,&request);
    assert(action.ok && !action.pending);
    chat.voice_state=APP_XIAOZHI_VOICE_COMPLETE;(void)ui_device_tick(&s,&chat,true,390);
    assert(body_enabled && !s.pending);
    request.operation=APP_VOICE_DEVICE_PERFORM;request.value=1;
    chat.voice_state=APP_XIAOZHI_VOICE_THINKING;
    assert(ui_device_apply(&s,&request).ok && s.pending);
    chat.voice_state=APP_XIAOZHI_VOICE_COMPLETE;
    assert(ui_device_tick(&s,&chat,true,400)==UI_DEVICE_PERFORM_SWAY && !s.pending && s.performing);
    body_performing=true;request.value=2;chat.voice_state=APP_XIAOZHI_VOICE_THINKING;
    assert(ui_device_apply(&s,&request).ok && s.perform_suppressed);
    chat.voice_state=APP_XIAOZHI_VOICE_COMPLETE;
    assert(ui_device_tick(&s,&chat,true,400)==UI_DEVICE_PERFORM_BUBBLE && s.perform_suppressed);
    body_performing=false;
    for(int value=2;value<=3;++value) {
        request.value=value;chat.voice_state=APP_XIAOZHI_VOICE_THINKING;
        assert(ui_device_apply(&s,&request).ok && s.pending);
        chat.voice_state=APP_XIAOZHI_VOICE_COMPLETE;
        assert(ui_device_tick(&s,&chat,true,400)==
            (value==2?UI_DEVICE_PERFORM_BUBBLE:UI_DEVICE_PERFORM_PEEK));
    }
    request.value=4;chat.voice_state=APP_XIAOZHI_VOICE_THINKING;
    assert(!ui_device_apply(&s,&request).ok);
    request.operation=APP_VOICE_DEVICE_ACTIONS;request.value=0;
    chat.voice_state=APP_XIAOZHI_VOICE_THINKING;
    assert(ui_device_apply(&s,&request).ok && !body_enabled);
    request.value=1;body_ready=false;
    assert(ui_device_apply(&s,&request).pending && ui_device_busy(&s));
    ++chat.voice_generation;
    (void)ui_device_tick(&s,&chat,true,410);
    assert(!body_enabled && !s.action_start_pending && !ui_device_busy(&s));
    request.generation=chat.voice_generation;
    assert(ui_device_apply(&s,&request).pending);
    (void)ui_device_tick(&s,&chat,true,1411);
    assert(!body_enabled && !s.action_start_pending);
    request.operation=APP_VOICE_DEVICE_MUSIC;request.value=APP_AUDIO_TRACK_GENERAL;
    assert(ui_device_apply(&s,&request).ok);
    chat.voice_state=APP_XIAOZHI_VOICE_COMPLETE;
    (void)ui_device_tick(&s,&chat,true,1500);assert(s.music);
    audio.state=APP_AUDIO_ERROR;audio.error=APP_AUDIO_NO_MEMORY;
    assert(ui_device_tick(&s,&chat,true,1510)==UI_DEVICE_NONE && s.music_recovering);
    audio=(app_audio_snapshot_t){.state=APP_AUDIO_IDLE};
    assert(ui_device_tick(&s,&chat,true,1511)==UI_DEVICE_LISTEN && !ui_device_busy(&s));
    chat.voice_state=APP_XIAOZHI_VOICE_THINKING;
    assert(ui_device_apply(&s,&request).ok);
    chat.voice_state=APP_XIAOZHI_VOICE_COMPLETE;
    (void)ui_device_tick(&s,&chat,true,1520);assert(s.music);
    audio=(app_audio_snapshot_t){.state=APP_AUDIO_IDLE};
    assert(ui_device_tick(&s,&chat,true,4521)==UI_DEVICE_NONE && s.music_recovering);
    assert(ui_device_tick(&s,&chat,true,4522)==UI_DEVICE_LISTEN && !ui_device_busy(&s));
    /* Owner confirmation is authoritative even before the next MCP poll. */
    request.operation=APP_VOICE_DEVICE_ACTIONS;request.value=1;
    chat.voice_state=APP_XIAOZHI_VOICE_THINKING;
    body_enabled=false;body_ready=false;
    (void)ui_device_tick(&s,&chat,true,5000);
    assert(ui_device_apply(&s,&request).pending && s.action_start_pending);
    body_ready=true;
    (void)ui_device_tick(&s,&chat,true,5001);
    assert(body_enabled && !s.action_start_pending);
    ++chat.voice_generation;
    (void)ui_device_tick(&s,&chat,true,6500);
    assert(body_enabled && body_ready && !ui_device_busy(&s));
    puts("PASS device settings, acknowledged action prep, deferred performance, music completion resume/stop, stale turn and page withdrawal");
}
