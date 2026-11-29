// SPDX-License-Identifier: Apache-2.0
#include "ui_device.h"
#include <stdio.h>
#include <string.h>

#define DEVICE_REPLY_LIMIT_MS 60000U
#define DEVICE_START_LIMIT_MS 1000U
#define MUSIC_START_LIMIT_MS 3000U

bool ui_device_busy(const ui_device_t *s)
{ return s && (s->pending || s->music || s->performing || s->action_start_pending); }

bool ui_device_stop(ui_device_t *s)
{
    if (!s) return false;
    const bool active=ui_device_busy(s);
    if (s->action_start_pending && s->body) (void)ui_body_control_set_actions(s->body,false,false);
    s->action_start_pending=false;
    s->performing=s->perform_seen=false;
    s->perform_started_ms=0U;
    s->pending=false;
    if (s->music && (!s->audio || app_audio_post(s->audio,APP_AUDIO_STOP)!=APP_AUDIO_OK)) return active;
    s->music=s->music_started=s->music_recovering=false;
    return active;
}

app_voice_device_reply_t ui_device_apply(void *context,const app_voice_device_request_t *request)
{
    ui_device_t *s=context;
    app_voice_device_reply_t reply={0};
    snprintf(reply.text,sizeof(reply.text),"This request is no longer available.");
    if (!s || !request || !s->chat || !s->home || !request->generation ||
        request->generation!=s->chat->voice_generation ||
        s->chat->voice_state<APP_XIAOZHI_VOICE_PREPARING ||
        s->chat->voice_state>APP_XIAOZHI_VOICE_DRAINING) return reply;
    app_settings_snapshot_t settings;
    if (!s->settings || app_settings_read(s->settings,&settings)!=APP_SETTINGS_OK) return reply;
    const app_voice_device_operation_t op=request->operation;
    if(op==APP_VOICE_DEVICE_FOLLOW)
        return s->follow_apply?s->follow_apply(s->follow_context,request):reply;
    if(s->follow_apply && (op==APP_VOICE_DEVICE_ACTIONS || op==APP_VOICE_DEVICE_MUSIC ||
        op==APP_VOICE_DEVICE_CAMERA || op==APP_VOICE_DEVICE_HOME || op==APP_VOICE_DEVICE_PERFORM)) {
        const app_voice_device_request_t stop={.operation=APP_VOICE_DEVICE_FOLLOW};
        (void)s->follow_apply(s->follow_context,&stop);
    }
    if (op==APP_VOICE_DEVICE_STATUS) {
        reply.ok=true;
        snprintf(reply.text,sizeof(reply.text),"Volume %u%%, brightness %u%%, wake %s, body actions %s.",
            settings.volume_percent,settings.brightness_percent,settings.wake_enabled?"on":"off",
            ui_body_control_actions_enabled(s->body) ? "on":"off");
    } else if (op==APP_VOICE_DEVICE_VOLUME || op==APP_VOICE_DEVICE_BRIGHTNESS) {
        const bool volume=op==APP_VOICE_DEVICE_VOLUME;
        if (request->value < (request->relative?-100:0) || request->value>100) return reply;
        int value=request->value;
        if (request->relative) value+=volume?settings.volume_percent:settings.brightness_percent;
        const int floor=volume?0:APP_SETTINGS_MIN_BRIGHTNESS;
        if (value<floor) value=floor;
        if (value>100) value=100;
        reply.ok=app_settings_set(s->settings,volume?APP_SETTINGS_VOLUME:APP_SETTINGS_BRIGHTNESS,
            (uint8_t)value)==APP_SETTINGS_OK;
        if (reply.ok) snprintf(reply.text,sizeof(reply.text),"Requested %s %d%%. Output and save are pending.",
            volume?"volume":"brightness",value);
    } else if (op==APP_VOICE_DEVICE_WAKE) {
        if (request->relative || request->value<0 || request->value>1) return reply;
        reply.ok=app_settings_set_wake(s->settings,request->value!=0)==APP_SETTINGS_OK;
        if (reply.ok) snprintf(reply.text,sizeof(reply.text),"Requested voice wake %s. Save is pending.",
            request->value?"on":"off");
    } else if (op==APP_VOICE_DEVICE_CAMERA || op==APP_VOICE_DEVICE_HOME ||
        op==APP_VOICE_DEVICE_MUSIC || op==APP_VOICE_DEVICE_ACTIONS ||
        op==APP_VOICE_DEVICE_PERFORM) {
        const bool numeric=op==APP_VOICE_DEVICE_MUSIC || op==APP_VOICE_DEVICE_ACTIONS ||
            op==APP_VOICE_DEVICE_PERFORM;
        if (request->relative || (!numeric && request->value) || s->pending || s->music ||
            ((op==APP_VOICE_DEVICE_CAMERA || op==APP_VOICE_DEVICE_HOME || op==APP_VOICE_DEVICE_MUSIC) && !s->audio) ||
            ((op==APP_VOICE_DEVICE_ACTIONS || op==APP_VOICE_DEVICE_PERFORM) && !s->body) ||
            (op==APP_VOICE_DEVICE_MUSIC && (request->value<0 || request->value>=APP_AUDIO_TRACK_COUNT)) ||
            (op==APP_VOICE_DEVICE_ACTIONS && request->value!=0 && request->value!=1) ||
            (op==APP_VOICE_DEVICE_PERFORM && (request->value<0 || request->value>3))) return reply;
        if (op==APP_VOICE_DEVICE_ACTIONS && request->value==0) {
            s->action_start_pending=false;
            s->performing=s->perform_seen=false;
            reply.ok=ui_body_control_set_actions(s->body,false,false);
            if (reply.ok) snprintf(reply.text,sizeof(reply.text),"Body actions are off and motor motion has been stopped.");
            return reply;
        }
        if (op==APP_VOICE_DEVICE_ACTIONS) {
            if (ui_body_control_actions_active(s->body)) {
                s->action_start_pending=false;
                reply.ok=true;
                snprintf(reply.text,sizeof(reply.text),"Body action mode is active; movement follows its safety gates.");
                return reply;
            }
            if (s->action_start_pending) {
                if (!ui_body_control_actions_enabled(s->body)) {
                    s->action_start_pending=false;
                    snprintf(reply.text,sizeof(reply.text),"Body action startup was cancelled before preparation completed.");
                    return reply;
                }
                reply.pending=true;
                snprintf(reply.text,sizeof(reply.text),"Waiting for the motor owner to confirm preparation.");
                return reply;
            }
            if (!ui_body_control_can_enable(s->body)) {
                snprintf(reply.text,sizeof(reply.text),"Body actions could not start. Check saved installation, upright posture and emergency stop.");
                return reply;
            }
            if (!ui_body_control_set_actions(s->body,true,true)) {
                snprintf(reply.text,sizeof(reply.text),"The motor owner refused to start the action session.");
                return reply;
            }
            if (ui_body_control_actions_active(s->body)) {
                reply.ok=true;
                snprintf(reply.text,sizeof(reply.text),"Body action mode is active; movement follows its safety gates.");
            } else {
                s->action_start_pending=true;
                s->action_generation=request->generation;
                s->action_requested_ms=s->now_ms;
                reply.pending=true;
                snprintf(reply.text,sizeof(reply.text),"Waiting for the motor owner to confirm preparation.");
            }
            return reply;
        }
        if (op==APP_VOICE_DEVICE_PERFORM) {
            if (!ui_body_control_actions_active(s->body)) {
                snprintf(reply.text,sizeof(reply.text),"No movement was queued. Start body action mode first.");
                return reply;
            }
            s->operation=op; s->generation=request->generation; s->requested_ms=s->now_ms; s->pending=true;
            s->requested_value=request->value;
            s->perform_suppressed=ui_body_control_performing(s->body);
            reply.ok=true;
            snprintf(reply.text,sizeof(reply.text),s->perform_suppressed?
                "The current body action continues. Only the new expression will play; its body action is discarded.":
                "The expression and body action will start after this spoken confirmation finishes.");
            return reply;
        }
        s->operation=op; s->generation=request->generation; s->requested_ms=s->now_ms; s->pending=true;
        s->requested_value=request->value;
        reply.ok=true;
        snprintf(reply.text,sizeof(reply.text),op==APP_VOICE_DEVICE_CAMERA?
            "Preview queued after this reply. Camera capture is not yet confirmed.":op==APP_VOICE_DEVICE_MUSIC?
            "Requested local song queued after this reply. Tap face once to stop music.":
            op==APP_VOICE_DEVICE_ACTIONS ? "Body action change queued after this reply; saved calibration and live posture must permit it.":
            "Return home queued after this reply.");
    }
    return reply;
}

ui_device_destination_t ui_device_tick(ui_device_t *s,const app_xiaozhi_snapshot_t *chat,bool home,uint32_t now)
{
    s->chat=chat; s->home=home; s->now_ms=now;
    if (!home) { (void)ui_device_stop(s); return UI_DEVICE_NONE; }
    /* Preparation belongs to the persistent action session once confirmed.
     * A delayed MCP acknowledgement or a new voice turn must not revoke it. */
    if (s->action_start_pending && ui_body_control_actions_active(s->body))
        s->action_start_pending=false;
    if (s->action_start_pending && (chat->voice_generation!=s->action_generation ||
        chat->voice_state==APP_XIAOZHI_VOICE_CANCELLED || chat->voice_state==APP_XIAOZHI_VOICE_FAILED ||
        (uint32_t)(now-s->action_requested_ms)>=DEVICE_START_LIMIT_MS)) {
        (void)ui_body_control_set_actions(s->body,false,false);
        s->action_start_pending=false;
    }
    if (s->music) {
        app_audio_snapshot_t audio;
        if (app_audio_read(s->audio,&audio)!=APP_AUDIO_OK) { (void)ui_device_stop(s); return UI_DEVICE_NONE; }
        s->music_snapshot=audio;
        if (s->music_recovering) {
            if (audio.state==APP_AUDIO_IDLE && !audio.pending) {
                s->music=s->music_started=s->music_recovering=false;
                return UI_DEVICE_LISTEN;
            }
            if ((uint32_t)(now-s->music_requested_ms)>=MUSIC_START_LIMIT_MS)
                s->music=s->music_started=s->music_recovering=false;
            return UI_DEVICE_NONE;
        }
        if (audio.local_music && audio.state!=APP_AUDIO_IDLE) s->music_started=true;
        if (audio.state==APP_AUDIO_ERROR || (!s->music_started &&
            (uint32_t)(now-s->music_requested_ms)>=MUSIC_START_LIMIT_MS)) {
            (void)app_audio_post(s->audio,APP_AUDIO_STOP);
            s->music_recovering=true;
            s->music_requested_ms=now;
            return UI_DEVICE_NONE;
        } else if (s->music_started && audio.state==APP_AUDIO_IDLE && !audio.pending) {
            s->music=s->music_started=false;
            return UI_DEVICE_LISTEN;
        }
    }
    if (!s->pending) return UI_DEVICE_NONE;
    if (chat->voice_generation!=s->generation || chat->voice_state==APP_XIAOZHI_VOICE_CANCELLED ||
        chat->voice_state==APP_XIAOZHI_VOICE_FAILED || (uint32_t)(now-s->requested_ms)>=DEVICE_REPLY_LIMIT_MS) {
        s->pending=false; return UI_DEVICE_NONE;
    }
    if (chat->voice_state!=APP_XIAOZHI_VOICE_COMPLETE) return UI_DEVICE_NONE;
    const app_voice_device_operation_t operation=s->operation;
    if (operation==APP_VOICE_DEVICE_MUSIC) {
        const app_audio_result_t result=app_audio_play_music(s->audio,(app_audio_track_id_t)s->requested_value);
        if (result==APP_AUDIO_BUSY) return UI_DEVICE_NONE;
        s->music=result==APP_AUDIO_OK; s->music_started=s->music_recovering=false;
        s->music_track=(app_audio_track_id_t)s->requested_value;
        s->music_requested_ms=now;
        memset(&s->music_snapshot,0,sizeof(s->music_snapshot));
        s->pending=false;
        return UI_DEVICE_NONE;
    }
    if (operation==APP_VOICE_DEVICE_PERFORM) {
        s->pending=false;
        if (!ui_body_control_actions_active(s->body)) return UI_DEVICE_NONE;
        s->performing=true;
        s->perform_seen=false;
        s->perform_started_ms=now;
        static const ui_device_destination_t acts[]={UI_DEVICE_PERFORM_LOOK,UI_DEVICE_PERFORM_SWAY,
            UI_DEVICE_PERFORM_BUBBLE,UI_DEVICE_PERFORM_PEEK};
        return acts[s->requested_value];
    }
    s->pending=false;
    return operation==APP_VOICE_DEVICE_CAMERA?UI_DEVICE_CAMERA:UI_DEVICE_HOME;
}
