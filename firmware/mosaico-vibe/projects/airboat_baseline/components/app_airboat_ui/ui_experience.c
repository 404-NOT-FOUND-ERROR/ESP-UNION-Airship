// SPDX-License-Identifier: Apache-2.0
#include "ui_experience.h"
#include <string.h>
#include <time.h>

#define LISTEN_WINDOW_MS 25000U
#define LOCAL_UTC_OFFSET_MIN (8 * 60)
#define CLOCK_EPOCH_MIN 1700000000LL
#define CHIME_WINDOW_MS 60000U
static const uint8_t invitation_opus[] = {
#include "invitation_opus.inc"
};
static const app_xiaozhi_prompt_t invitation = {.data = invitation_opus, .size = sizeof(invitation_opus)};
void ui_experience_init(ui_experience_t *s,app_remote_handle_t remote,app_xiaozhi_handle_t session)
{
    memset(s,0,sizeof(*s)); app_experience_init(&s->scene);
    s->remote=remote; s->session=session;
}
void ui_experience_attach_audio(ui_experience_t *s, app_audio_handle_t audio) { s->audio=audio; }

static app_voice_time_reply_t apply_time(void *context, const app_voice_time_request_t *request)
{
    ui_experience_t *s=context;
    app_time_kind_t kind;
    switch (request->kind) {
    case APP_VOICE_WALK: kind=APP_TIME_INVITATION; break;
    case APP_VOICE_TIMER: kind=APP_TIME_COUNTDOWN; break;
    case APP_VOICE_ALARM: kind=APP_TIME_ALARM; break;
    default: return (app_voice_time_reply_t){.result=APP_VOICE_TIME_UNAVAILABLE};
    }
    app_voice_time_reply_t reply={.result=APP_VOICE_TIME_UNAVAILABLE};
    if (!s->time_context_open) return reply;
    /* The first scene turn contains our own audio, not a reply from the user. */
    if (request->action!=APP_VOICE_TIME_READ && s->scene.view.phase==APP_EXPERIENCE_ACTIVE &&
        s->completed_turns==s->intro_reply_turns) return reply;
    if (request->action==APP_VOICE_TIME_CANCEL) {
        const bool removed=kind==APP_TIME_INVITATION ? app_experience_cancel_booking(&s->scene) :
            app_time_cancel(&s->scene.time,kind);
        reply.result=removed ? APP_VOICE_TIME_OK : APP_VOICE_TIME_EMPTY;
        return reply;
    }
    if (kind==APP_TIME_ALARM && s->unix_s<CLOCK_EPOCH_MIN) {
        reply.result=APP_VOICE_TIME_CLOCK;
        return reply;
    }
    if (request->action==APP_VOICE_TIME_SET) {
        bool stored=false;
        if (kind==APP_TIME_ALARM)
            stored=app_time_set_alarm(&s->scene.time,s->unix_s,LOCAL_UTC_OFFSET_MIN,request->hour,request->minute);
        else if (request->seconds && request->seconds<=APP_TIME_DAY_MS/1000U) {
            const uint32_t delay_ms=request->seconds*1000U;
            stored=kind==APP_TIME_INVITATION ? app_experience_book(&s->scene,delay_ms,s->now_ms) :
                app_time_set_after(&s->scene.time,kind,s->now_ms,delay_ms);
        }
        if (!stored) return reply;
        if (kind==APP_TIME_INVITATION) {
            s->close_after_booking=true;
            s->booking_reply_turns=s->completed_turns;
        }
    } else if (request->action!=APP_VOICE_TIME_READ) return reply;
    uint32_t remaining,late;
    if (app_time_read(&s->scene.time,kind,s->now_ms,s->unix_s,&remaining,&late)) {
        reply.result=APP_VOICE_TIME_OK;
        reply.seconds=remaining/1000U+(remaining%1000U!=0U);
    } else reply.result=APP_VOICE_TIME_EMPTY;
    return reply;
}

static void deliver_chime(ui_experience_t *s, app_time_kind_t kind, bool audio_idle)
{
    uint32_t remaining,late;
    if (!app_time_read(&s->scene.time,kind,s->now_ms,s->unix_s,&remaining,&late) || remaining) return;
    if (late>=CHIME_WINDOW_MS || (audio_idle && s->audio &&
        app_audio_post(s->audio,APP_AUDIO_CHIME)==APP_AUDIO_OK))
        (void)app_time_take(&s->scene.time,kind,s->now_ms,s->unix_s);
}
static void cancel_voice(ui_experience_t *s)
{
    s->close_after_booking=false;
    if (s->scene.view.voice_generation && s->session)
        (void)app_xiaozhi_post(s->session,APP_XIAOZHI_VOICE_CANCEL);
}
void ui_experience_tick(ui_experience_t *s,const app_xiaozhi_snapshot_t *chat,
    bool available,bool home,bool manual,uint32_t now)
{
    const bool active=chat->voice_state>=APP_XIAOZHI_VOICE_PREPARING &&
        chat->voice_state<=APP_XIAOZHI_VOICE_DRAINING;
    app_experience_request_t request;
    if (app_remote_take_experience(s->remote,&request)) {
        const bool cancel=request.action==APP_EXPERIENCE_CANCEL &&
            s->scene.view.phase==APP_EXPERIENCE_ACTIVE;
        if (app_experience_request(&s->scene,&request,now) && cancel) cancel_voice(s);
    }
    if (manual && (s->scene.view.phase==APP_EXPERIENCE_SCHEDULED ||
                   s->scene.view.phase==APP_EXPERIENCE_PENDING)) {
        (void)app_experience_cancel_booking(&s->scene);
        s->scene.view.phase=APP_EXPERIENCE_CANCELLED;
        s->scene.view.remaining_ms=0U; ++s->scene.view.revision;
    }
    if (s->scene.view.phase==APP_EXPERIENCE_ACTIVE) {
        if (!home || manual) {
            cancel_voice(s); app_experience_finish(&s->scene,false,now);
        } else if (!active || chat->voice_state==APP_XIAOZHI_VOICE_FAILED) {
            app_experience_finish(&s->scene,chat->voice_state==APP_XIAOZHI_VOICE_FAILED,now);
        } else if (chat->voice_state==APP_XIAOZHI_VOICE_LISTENING) {
            if (!s->waiting || chat->voice_generation!=s->observed_generation) {
                s->waiting=true; s->waiting_since=now; s->observed_generation=chat->voice_generation;
            }
            if ((uint32_t)(now-s->waiting_since)>=LISTEN_WINDOW_MS) {
                cancel_voice(s); app_experience_finish(&s->scene,false,now);
            }
        } else s->waiting=false;
        /* Auto relisten creates a new voice generation, within the same scene. */
        if (active && s->scene.view.phase==APP_EXPERIENCE_ACTIVE && chat->voice_generation)
            s->scene.view.voice_generation=chat->voice_generation;
    }
    s->now_ms=now;
    s->unix_s=(int64_t)time(NULL);
    if (s->unix_s<CLOCK_EPOCH_MIN) s->unix_s=0;
    s->time_context_open=home && !manual && active;
    s->completed_turns=chat->completed_turns;
    if (s->close_after_booking) {
        if (!s->time_context_open) s->close_after_booking=false;
        else if (chat->completed_turns!=s->booking_reply_turns &&
                 chat->voice_state==APP_XIAOZHI_VOICE_LISTENING) {
            s->close_after_booking=false;
            (void)app_xiaozhi_post(s->session,APP_XIAOZHI_VOICE_CANCEL);
            app_experience_finish(&s->scene,false,now);
        }
    }
    app_xiaozhi_service_time(s->session,apply_time,s);
    deliver_chime(s,APP_TIME_ALARM,!active && !manual);
    deliver_chime(s,APP_TIME_COUNTDOWN,!active && !manual);
    if (app_experience_tick(&s->scene,available && home && !manual && !active,now)) {
        uint32_t generation=0U;
        if (s->session && app_xiaozhi_prompt(s->session,&invitation,&generation)==APP_XIAOZHI_OK) {
            app_experience_dispatched(&s->scene,generation); s->waiting=false;
            s->intro_reply_turns=chat->completed_turns;
        }
    }
    app_remote_publish_experience(s->remote,&s->scene.view);
}
