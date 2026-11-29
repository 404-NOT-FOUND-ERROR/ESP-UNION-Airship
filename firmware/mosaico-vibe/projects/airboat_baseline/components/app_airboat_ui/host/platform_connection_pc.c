// SPDX-License-Identifier: Apache-2.0
/* Deterministic connection fixture: no host Wi-Fi, credentials or cloud access. */
#include "app_network.h"
#include "app_xiaozhi.h"
#include "app_airboat_clock.h"
#include "session_dialogue.h"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define PC_XIAOZHI_STANDBY_DELAY_MS 2000U
struct app_network { SRWLOCK lock; app_network_snapshot_t value; uint32_t configured; bool pending; };
struct app_xiaozhi {
    app_network_handle_t network; app_xiaozhi_snapshot_t value;
    uint32_t changed; bool stopped;
    uint32_t voice_changed;
    bool proactive, one_shot;
    unsigned device_sequence;
    bool device_pending;
    app_voice_device_request_t device_request;
    session_dialogue_t dialogue;
};
app_network_result_t app_network_create(app_network_handle_t *out)
{
    if (!out || *out) return APP_NETWORK_ARGUMENT;
    *out=calloc(1,sizeof(**out));
    if (!*out) return APP_NETWORK_MEMORY;
    InitializeSRWLock(&(*out)->lock);
    (*out)->value.simulated=true; return APP_NETWORK_OK;
}
app_network_result_t app_network_post(app_network_handle_t s,app_network_action_t action)
{
    if (!s) return APP_NETWORK_ARGUMENT;
    AcquireSRWLockExclusive(&s->lock);
    if (action==APP_NETWORK_CONFIGURE) {
        if (s->value.setup_open) { ReleaseSRWLockExclusive(&s->lock); return APP_NETWORK_OK; }
        s->value.setup_open=true; s->value.state=APP_NETWORK_SETUP;
        strcpy(s->value.setup_ssid,"AirBoat-SIM"); strcpy(s->value.setup_password,"SIM-ONLY-123");
        s->configured=app_airboat_clock_now_ms(); s->pending=true;
    } else if (action==APP_NETWORK_CLOSE_SETUP) { s->value.setup_open=false; s->pending=false; }
    else { s->configured=app_airboat_clock_now_ms()-3000U; s->pending=true; }
    ReleaseSRWLockExclusive(&s->lock);
    return APP_NETWORK_OK;
}
app_network_result_t app_network_read(app_network_handle_t s,app_network_snapshot_t *out)
{
    if (!s || !out) return APP_NETWORK_ARGUMENT;
    AcquireSRWLockExclusive(&s->lock);
    const uint32_t elapsed=app_airboat_clock_now_ms()-s->configured;
    if (s->pending && elapsed>=3000U) s->value.state=APP_NETWORK_CONNECTING;
    if (s->pending && elapsed>=4000U) {
        s->value.online=true; s->value.clock_ready=true; s->value.saved=true;
        s->value.setup_open=false; s->value.state=APP_NETWORK_ONLINE; s->pending=false;
        s->value.setup_password[0]='\0'; strcpy(s->value.ip,"192.0.2.10");
        ++s->value.generation;
    }
    *out=s->value; ReleaseSRWLockExclusive(&s->lock); return APP_NETWORK_OK;
}
app_network_result_t app_network_destroy(app_network_handle_t *handle)
{
    if (!handle) return APP_NETWORK_ARGUMENT;
    free(*handle); *handle=NULL; return APP_NETWORK_OK;
}
app_xiaozhi_result_t app_xiaozhi_create(app_network_handle_t net,app_xiaozhi_handle_t *out)
{
    if (!net || !out || *out) return APP_XIAOZHI_ARGUMENT;
    *out=calloc(1,sizeof(**out));
    if (!*out) return APP_XIAOZHI_MEMORY;
    (*out)->network=net; (*out)->value.simulated=true;
    session_dialogue_reset(&(*out)->dialogue,0U); return APP_XIAOZHI_OK;
}
app_xiaozhi_result_t app_xiaozhi_create_with_audio(app_network_handle_t net,app_audio_handle_t audio,app_xiaozhi_handle_t *out)
{
    (void)audio; return app_xiaozhi_create(net,out);
}
app_xiaozhi_result_t app_xiaozhi_post(app_xiaozhi_handle_t s,app_xiaozhi_action_t action)
{
    if (!s) return APP_XIAOZHI_ARGUMENT;
    const uint32_t now=app_airboat_clock_now_ms();
    if (action==APP_XIAOZHI_VOICE_CANCEL) {
        s->value.voice_state=APP_XIAOZHI_VOICE_CANCELLED; s->value.state=APP_XIAOZHI_STANDBY;
        s->value.photo_state=APP_XIAOZHI_PHOTO_CANCELLED;
    } else if (action==APP_XIAOZHI_VOICE_START) {
        s->proactive=false; s->one_shot=false;
        s->value.voice_state=APP_XIAOZHI_VOICE_PREPARING; s->voice_changed=now;
        ++s->value.voice_generation; s->stopped=false;
        s->value.photo_state=APP_XIAOZHI_PHOTO_IDLE;
        if(s->value.state==APP_XIAOZHI_STANDBY || s->value.state==APP_XIAOZHI_STOPPED) {
            s->value.state=APP_XIAOZHI_CHECKING; s->changed=now;
        }
    } else if (action==APP_XIAOZHI_VOICE_FINISH) {
        if(s->value.voice_state==APP_XIAOZHI_VOICE_LISTENING) {
            s->value.voice_state=APP_XIAOZHI_VOICE_SENDING; s->voice_changed=now;
        }
    } else if (action==APP_XIAOZHI_STOP) {
        s->stopped=true; s->value.state=APP_XIAOZHI_STOPPED; s->value.voice_state=APP_XIAOZHI_VOICE_CANCELLED;
    } else if (action==APP_XIAOZHI_RECONNECT) {
        s->stopped=false; s->value.state=APP_XIAOZHI_OFFLINE; s->value.voice_state=APP_XIAOZHI_VOICE_IDLE;
    }
    else if (s->value.state==APP_XIAOZHI_STANDBY) {
        s->value.state=APP_XIAOZHI_CHECKING; s->changed=app_airboat_clock_now_ms();
    } else if (s->value.state==APP_XIAOZHI_READY || s->value.state==APP_XIAOZHI_CHECKED) {
        s->value.state=APP_XIAOZHI_CHECKING; s->changed=app_airboat_clock_now_ms();
    }
    return APP_XIAOZHI_OK;
}
void app_xiaozhi_service_time(app_xiaozhi_handle_t s, app_voice_time_apply_t apply, void *context)
{ (void)s; (void)apply; (void)context; }
void app_xiaozhi_service_device(app_xiaozhi_handle_t s, app_voice_device_apply_t apply, void *context)
{
    const char *path=getenv("AIRBOAT_PC_DEVICE_FILE");
    if (!s || !apply || !path || s->value.voice_state!=APP_XIAOZHI_VOICE_THINKING) return;
    if (!s->device_pending) {
        FILE *file=fopen(path,"rb");
        unsigned sequence=0,operation=0;int value=0,relative=0;
        const bool read=file && fscanf(file,"%u %u %d %d",&sequence,&operation,&value,&relative)==4;
        if (file) fclose(file);
        if (!read || !sequence || sequence==s->device_sequence) return;
        s->device_sequence=sequence;
        s->device_request=(app_voice_device_request_t){.operation=(app_voice_device_operation_t)operation,
            .value=value,.relative=relative!=0,.generation=s->value.voice_generation};
        s->device_pending=true;
    }
    if (s->device_request.generation!=s->value.voice_generation) { s->device_pending=false; return; }
    const app_voice_device_reply_t reply=apply(context,&s->device_request);
    if (reply.pending) return;
    s->device_pending=false;
    const unsigned operation=(unsigned)s->device_request.operation;
    if (reply.ok && (operation==APP_VOICE_DEVICE_CAMERA || operation==APP_VOICE_DEVICE_HOME ||
        operation==APP_VOICE_DEVICE_MUSIC || operation==APP_VOICE_DEVICE_PERFORM)) s->one_shot=true;
    fprintf(stderr,"airboat_device: {\"sequence\":%u,\"operation\":%u,\"ok\":%d,\"simulated\":true}\n",
        s->device_sequence,operation,reply.ok);
}
app_xiaozhi_result_t app_xiaozhi_read(app_xiaozhi_handle_t s,app_xiaozhi_snapshot_t *out)
{
    if (!s || !out) return APP_XIAOZHI_ARGUMENT;
    const uint32_t now=app_airboat_clock_now_ms();
    const bool long_dialogue=getenv("AIRBOAT_PC_DIALOGUE_LONG")!=NULL;
    const bool photo=getenv("AIRBOAT_PC_PHOTO")!=NULL;
    const bool save_photo=getenv("AIRBOAT_PC_SAVE_PHOTO")!=NULL;
    const uint32_t thinking_ms=save_photo ? 3500U : photo ? 3000U : 700U;
    app_network_snapshot_t net;
    (void)app_network_read(s->network,&net);
    if (!s->stopped && net.online) {
        if (s->value.state==APP_XIAOZHI_OFFLINE) {
            s->value.state=APP_XIAOZHI_BINDING; s->changed=now;
            ++s->value.generation; strcpy(s->value.activation_code,"123456");
        } else if (s->value.state==APP_XIAOZHI_BINDING && (uint32_t)(now-s->changed)>=2500U) {
            s->value.state=APP_XIAOZHI_CHECKING; s->changed=now;
            s->value.activation_code[0]='\0'; s->value.websocket=true;
        } else if (s->value.state==APP_XIAOZHI_CHECKING && (uint32_t)(now-s->changed)>=700U) {
            s->value.state=APP_XIAOZHI_CHECKED; s->value.sample_rate=24000U; s->value.frame_ms=60U;
            ++s->value.link_checks; s->changed=now;
        } else if (s->value.state==APP_XIAOZHI_CHECKED &&
                   !(s->value.voice_state>=APP_XIAOZHI_VOICE_PREPARING && s->value.voice_state<=APP_XIAOZHI_VOICE_DRAINING) &&
                   (uint32_t)(now-s->changed)>=PC_XIAOZHI_STANDBY_DELAY_MS) {
            s->value.state=APP_XIAOZHI_STANDBY;
        }
        if(s->value.state==APP_XIAOZHI_CHECKED) {
            const uint32_t age=now-s->voice_changed;
            if(s->value.voice_state==APP_XIAOZHI_VOICE_PREPARING && age>=300U) {
                s->value.voice_state=s->proactive ? APP_XIAOZHI_VOICE_THINKING : APP_XIAOZHI_VOICE_LISTENING;
                s->voice_changed=now;
            } else if(s->value.voice_state==APP_XIAOZHI_VOICE_LISTENING && age>=1400U) {
                s->value.voice_state=APP_XIAOZHI_VOICE_THINKING; s->voice_changed=now;
            }
            else if(s->value.voice_state==APP_XIAOZHI_VOICE_SENDING && age>=150U)
                s->value.voice_state=APP_XIAOZHI_VOICE_THINKING;
            else if(s->value.voice_state==APP_XIAOZHI_VOICE_THINKING && age>=thinking_ms)
                s->value.voice_state=APP_XIAOZHI_VOICE_SPEAKING;
            else if(s->value.voice_state==APP_XIAOZHI_VOICE_SPEAKING && age>=(photo ? 5200U : long_dialogue ? 9950U : 2200U))
                s->value.voice_state=APP_XIAOZHI_VOICE_DRAINING;
            else if(s->value.voice_state==APP_XIAOZHI_VOICE_DRAINING && age>=(photo ? 5500U : long_dialogue ? 10250U : 2500U)) {
                s->value.voice_state=s->one_shot ? APP_XIAOZHI_VOICE_COMPLETE : APP_XIAOZHI_VOICE_PREPARING;
                ++s->value.completed_turns;
                s->proactive=false;
                if (!s->one_shot) ++s->value.voice_generation;
                s->changed=s->voice_changed=now;
            }
        }
    }
    const app_xiaozhi_voice_state_t voice=s->value.voice_state;
    if (save_photo && voice==APP_XIAOZHI_VOICE_THINKING) {
        const uint32_t age=now-s->voice_changed;
        s->value.photo_generation=s->value.voice_generation;
        s->value.photo_state=age<3000U ? APP_XIAOZHI_PHOTO_COUNTDOWN : APP_XIAOZHI_PHOTO_SAVING;
        s->value.photo_seconds=age<3000U ? (uint8_t)((3999U-age)/1000U) : 0;
    } else if (photo && voice==APP_XIAOZHI_VOICE_THINKING) {
        s->value.vision_ready=true; s->value.photo_generation=s->value.voice_generation;
        s->value.photo_state=(uint32_t)(now-s->voice_changed)<1200U ?
            APP_XIAOZHI_PHOTO_CAPTURING : APP_XIAOZHI_PHOTO_EXPLAINING;
    } else if ((photo || save_photo) && voice==APP_XIAOZHI_VOICE_SPEAKING)
        s->value.photo_state=APP_XIAOZHI_PHOTO_COMPLETE;
    const bool active=voice>=APP_XIAOZHI_VOICE_PREPARING && voice<=APP_XIAOZHI_VOICE_DRAINING;
    if (active && s->dialogue.view.generation!=s->value.voice_generation)
        session_dialogue_reset(&s->dialogue,s->value.voice_generation);
    else if (!active && s->dialogue.view.generation) session_dialogue_reset(&s->dialogue,0U);
    if (voice==APP_XIAOZHI_VOICE_THINKING && !s->dialogue.started) {
        const char *comfort_reply = getenv("AIRBOAT_PC_COMFORT_REPLY_FILE");
        FILE *reply = comfort_reply && !s->proactive ? fopen(comfort_reply, "rb") : NULL;
        char input[64] = {0};
        if (reply) {
            (void)fgets(input, sizeof(input), reply);
            fclose(reply);
        }
        session_dialogue_user(&s->dialogue,input[0] ? input : "你好，陪我去绿道散步吧。");
        session_dialogue_emotion(&s->dialogue,0U,"happy");
        session_dialogue_start(&s->dialogue,0U);
        session_dialogue_sentence(&s->dialogue,0U,long_dialogue ?
            "你好，我是你的空中伙伴。今天我们沿着绿道慢慢走，看看身边的树木和天空，放松肩膀，感受呼吸的节奏。走到前面的路口时，再一起选择喜欢的方向。" :
            s->one_shot ? "咦，你来啦！" :
            s->proactive ? "带我出去透透气吧，我们一起走走？" : "你好，我是你的空中伙伴。");
        session_dialogue_emotion(&s->dialogue,long_dialogue ? 100U : 12U,"relaxed");
        session_dialogue_sentence(&s->dialogue,long_dialogue ? 100U : 12U,"我们沿着绿道慢慢走，看看今天的风景。");
    }
    s->value.played_samples=0U;
    if (voice==APP_XIAOZHI_VOICE_SPEAKING || voice==APP_XIAOZHI_VOICE_DRAINING) {
        const uint32_t age=now-s->voice_changed;
        const uint32_t initial_wait=photo ? 3250U : 950U;
        if (age>initial_wait) s->value.played_samples=(age-initial_wait)*24U;
    }
    session_dialogue_present(&s->dialogue,s->value.voice_generation,s->value.played_samples,24000U,60U,
        voice==APP_XIAOZHI_VOICE_SPEAKING || voice==APP_XIAOZHI_VOICE_DRAINING);
    *out=s->value; return APP_XIAOZHI_OK;
}
app_xiaozhi_result_t app_xiaozhi_read_dialogue(app_xiaozhi_handle_t s,app_xiaozhi_dialogue_t *out)
{
    if (!s || !out) return APP_XIAOZHI_ARGUMENT;
    *out=s->dialogue.view; return APP_XIAOZHI_OK;
}
app_xiaozhi_result_t app_xiaozhi_prompt(app_xiaozhi_handle_t s,const app_xiaozhi_prompt_t *prompt,uint32_t *generation)
{
    if (!s || !prompt || !prompt->data || !prompt->size || !generation) return APP_XIAOZHI_ARGUMENT;
    if (s->value.voice_state>=APP_XIAOZHI_VOICE_PREPARING &&
        s->value.voice_state<=APP_XIAOZHI_VOICE_DRAINING) return APP_XIAOZHI_BUSY;
    const app_xiaozhi_result_t result=app_xiaozhi_post(s,APP_XIAOZHI_VOICE_START);
    if (result==APP_XIAOZHI_OK) {
        s->proactive=true; s->one_shot=prompt->one_shot;
        *generation=s->value.voice_generation;
    }
    return result;
}
app_xiaozhi_result_t app_xiaozhi_destroy(app_xiaozhi_handle_t *handle)
{
    if (!handle) return APP_XIAOZHI_ARGUMENT;
    free(*handle); *handle=NULL; return APP_XIAOZHI_OK;
}
