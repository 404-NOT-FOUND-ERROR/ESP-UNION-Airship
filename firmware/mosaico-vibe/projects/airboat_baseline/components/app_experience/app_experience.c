// SPDX-License-Identifier: Apache-2.0
#include "app_experience.h"
#include <string.h>

#define DELIVERY_WINDOW_MS 30000U
static void phase(app_experience_t *s, app_experience_phase_t next)
{
    s->view.phase=next;
    if (++s->view.revision==0U) ++s->view.revision;
}
void app_experience_init(app_experience_t *s) { memset(s,0,sizeof(*s)); }
bool app_experience_book(app_experience_t *s, uint32_t delay_ms, uint32_t now)
{
    if (!s || !app_time_set_after(&s->time,APP_TIME_INVITATION,now,delay_ms)) return false;
    if (s->view.phase!=APP_EXPERIENCE_ACTIVE &&
        (s->view.phase!=APP_EXPERIENCE_PENDING || s->pending_booking)) {
        s->pending_booking=false;
        s->view.remaining_ms=delay_ms;
        phase(s,APP_EXPERIENCE_SCHEDULED);
    }
    return true;
}
bool app_experience_cancel_booking(app_experience_t *s)
{
    if (!s || !app_time_cancel(&s->time,APP_TIME_INVITATION)) return false;
    if (s->view.phase==APP_EXPERIENCE_SCHEDULED || s->pending_booking) {
        s->pending_booking=false;
        s->view.remaining_ms=0U;
        phase(s,APP_EXPERIENCE_CANCELLED);
    }
    return true;
}
bool app_experience_request(app_experience_t *s,const app_experience_request_t *r,uint32_t now)
{
    if (!s || !r || (int)r->action<0 || r->action>APP_EXPERIENCE_CANCEL || !r->sequence ||
        (s->has_sequence && (!((uint32_t)(r->sequence-s->sequence)) ||
         (uint32_t)(r->sequence-s->sequence)>=0x80000000U))) return false;
    if (r->action==APP_EXPERIENCE_SCHEDULE && (!r->delay_ms || r->delay_ms>APP_TIME_DAY_MS)) return false;
    s->sequence=r->sequence; s->has_sequence=true;
    if (r->action==APP_EXPERIENCE_CANCEL) {
        (void)app_time_cancel(&s->time,APP_TIME_INVITATION);
        s->pending_booking=false;
        s->view.remaining_ms=0U; phase(s,APP_EXPERIENCE_CANCELLED);
        s->has_ended=true; s->ended_ms=now; return true;
    }
    if (s->view.phase==APP_EXPERIENCE_ACTIVE || s->view.phase==APP_EXPERIENCE_PENDING) return false;
    if (++s->view.epoch==0U) ++s->view.epoch;
    s->view.voice_generation=0U; s->since_ms=now;
    if (r->action==APP_EXPERIENCE_SCHEDULE) {
        return app_experience_book(s,r->delay_ms,now);
    } else {
        (void)app_time_cancel(&s->time,APP_TIME_INVITATION);
        s->pending_booking=false;
        s->view.remaining_ms=0U;
        phase(s,APP_EXPERIENCE_PENDING);
    }
    return true;
}
bool app_experience_tick(app_experience_t *s,bool available,uint32_t now)
{
    if (s->view.phase==APP_EXPERIENCE_ACTIVE) return false;
    if (s->view.phase!=APP_EXPERIENCE_PENDING) {
        uint32_t late=0U;
        if (!app_time_read(&s->time,APP_TIME_INVITATION,now,0,&s->view.remaining_ms,&late)) return false;
        if (s->view.remaining_ms) {
            if (s->view.phase!=APP_EXPERIENCE_SCHEDULED) phase(s,APP_EXPERIENCE_SCHEDULED);
            return false;
        }
        s->pending_booking=true;
        if (++s->view.epoch==0U) ++s->view.epoch;
        s->view.voice_generation=0U;
        /* Use the original due time; a delayed caller cannot renew delivery. */
        s->since_ms=now-late; phase(s,APP_EXPERIENCE_PENDING);
    }
    if (s->view.phase!=APP_EXPERIENCE_PENDING) return false;
    if ((uint32_t)(now-s->since_ms)>=DELIVERY_WINDOW_MS) {
        if (s->pending_booking) (void)app_experience_cancel_booking(s);
        phase(s,APP_EXPERIENCE_EXPIRED); return false;
    }
    /* Both immediate and timed requests are explicit user choices. Future
     * sensor-driven invitations apply their own cooldown before admission. */
    return available;
}
void app_experience_dispatched(app_experience_t *s,uint32_t generation)
{
    if (s->view.phase!=APP_EXPERIENCE_PENDING || !generation) return;
    if (s->pending_booking) {
        (void)app_time_cancel(&s->time,APP_TIME_INVITATION);
        s->pending_booking=false;
    }
    s->view.voice_generation=generation; phase(s,APP_EXPERIENCE_ACTIVE);
}
void app_experience_finish(app_experience_t *s,bool failed,uint32_t now)
{
    if (s->view.phase!=APP_EXPERIENCE_ACTIVE) return;
    phase(s,failed ? APP_EXPERIENCE_FAILED : APP_EXPERIENCE_COMPLETE);
    s->ended_ms=now; s->has_ended=true;
}
