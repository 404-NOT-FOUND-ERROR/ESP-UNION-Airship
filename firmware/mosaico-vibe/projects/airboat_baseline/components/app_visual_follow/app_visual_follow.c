// SPDX-License-Identifier: Apache-2.0
#include "app_visual_follow.h"
#include <math.h>
#include <string.h>
#define ACQUIRE_FRAMES 3U
#define HEAD_COOLDOWN_MS 5000U
#define PUSH_MS 2400U
#define COAST_MS 1600U
void app_visual_follow_start(app_visual_follow_t *s)
{
    const uint64_t generation=s->generation+1U;
    memset(s,0,sizeof(*s));app_person_follow_init(&s->target);
    s->target.reacquire_ms=APP_VISUAL_FOLLOW_FRESH_MS;
    s->state=APP_VISUAL_ACQUIRE;s->generation=generation?generation:1U;
}
void app_visual_follow_stop(app_visual_follow_t *s)
{ if(s){s->state=APP_VISUAL_OFF;s->have_episode=false;s->head_wait=false;} }
void app_visual_follow_head_settled(app_visual_follow_t *s,uint32_t now)
{
    if(!s || !s->head_wait)return;
    s->head_wait=false;s->head_floor_ms=now;s->last_head_ms=now;
    s->state=APP_VISUAL_ACQUIRE;s->stable_frames=0;
    app_person_follow_reset(&s->target);
    s->target.reacquire_ms=APP_VISUAL_FOLLOW_FRESH_MS;
    s->have_episode=false;s->edge_frames=0;++s->generation;
    /* A tilted camera changes box height. Keep width as the distance anchor. */
}
void app_visual_follow_update(app_visual_follow_t *s,uint32_t epoch,uint32_t seq,uint64_t captured,
    uint32_t w,uint32_t h,const app_person_follow_rect_t *boxes,uint8_t count,uint64_t now,
    app_visual_follow_output_t *out)
{
    *out=(app_visual_follow_output_t){0};
    if(!s || s->state==APP_VISUAL_OFF)return;
    if(!w || !h || !epoch || !seq) {
        if(s->state==APP_VISUAL_TRACK)s->state=APP_VISUAL_LOST;
        return;
    }
    if(now<captured || now-captured>=APP_VISUAL_FOLLOW_FRESH_MS*1000ULL) {
        if(s->state==APP_VISUAL_TRACK)s->state=APP_VISUAL_LOST;
        return;
    }
    const uint32_t now_ms=(uint32_t)(now/1000U);
    if(s->state==APP_VISUAL_LOST)return;
    if(captured/1000U<s->head_floor_ms)return;
    const bool new_frame=seq!=s->sequence || epoch!=s->epoch;
    if(new_frame) {
        if(s->epoch && epoch!=s->epoch){s->state=APP_VISUAL_LOST;return;}
        s->sequence=seq;s->epoch=epoch;
        if(!app_person_follow_publish(&s->target,epoch,seq,(int64_t)(captured/1000U),w,h,
            boxes,count,(int64_t)(now/1000U),APP_VISUAL_FOLLOW_FRESH_MS)) {
            if(s->state==APP_VISUAL_TRACK)s->state=APP_VISUAL_LOST;
            return;
        }
        if(s->state==APP_VISUAL_ACQUIRE) {
            if(count!=1U){s->stable_frames=0;return;}
            app_person_follow_mapping_t map;
            if(!app_person_follow_mapping_init(&map,w,h,(app_person_follow_rect_t){0,0,(int)w,(int)h}))return;
            if(!app_person_follow_select(&s->target,&map,(boxes[0].x1+boxes[0].x2)/2,
                (boxes[0].y1+boxes[0].y2)/2))return;
            const float size=(float)(boxes[0].x2-boxes[0].x1)/w;
            if(size<0.06f || size>0.65f){s->stable_frames=0;return;}
            if(s->stable_frames && fabsf(size-s->filtered_size)>s->filtered_size*.20f)s->stable_frames=0;
            s->filtered_size=size;
            if(++s->stable_frames<ACQUIRE_FRAMES)return;
            if(!s->reference_size)s->reference_size=size;
            s->state=APP_VISUAL_TRACK;
        }
        if(s->target.state==APP_PERSON_FOLLOW_LOST ||
            (s->state==APP_VISUAL_TRACK && s->target.state==APP_PERSON_FOLLOW_READY)) {
            s->state=APP_VISUAL_LOST;return;
        }
        if(s->target.state!=APP_PERSON_FOLLOW_SELECTED)return;
        ++s->generation;
        const app_person_follow_rect_t b=s->target.boxes[s->target.selected_index].box;
        s->center_x=(float)(b.x1+b.x2)/(2*w);s->center_y=(float)(b.y1+b.y2)/(2*h);
        const float size=(float)(b.x2-b.x1)/w;
        s->filtered_size+=0.45f*(size-s->filtered_size);
        if(!s->head_wait && (uint32_t)(now_ms-s->last_head_ms)>=HEAD_COOLDOWN_MS) {
            const bool far=s->filtered_size<s->reference_size*.86f && s->center_y<.38f;
            const bool near=s->filtered_size>s->reference_size*1.18f && s->center_y>.62f;
            /* Never jump from one extreme to the other in a single servo move. */
            const int desired=far?(s->head_degrees<10?s->head_degrees+10:10):
                near?(s->head_degrees> -10?s->head_degrees-10:-10):s->head_degrees;
            if(desired!=s->head_degrees && ++s->edge_frames>=2U) {
                s->head_degrees=desired;s->head_wait=true;s->state=APP_VISUAL_HEAD;
                s->have_episode=false;++s->generation;
                out->head_request=true;out->head_degrees=desired;return;
            }
            if(!far && !near)s->edge_frames=0;
        }
    }
    if(s->head_wait || s->state!=APP_VISUAL_TRACK)return;
    (void)app_person_follow_tick(&s->target,(int64_t)(now/1000U),APP_VISUAL_FOLLOW_FRESH_MS);
    if(s->target.state==APP_PERSON_FOLLOW_LOST){s->state=APP_VISUAL_LOST;return;}
    if(s->target.state!=APP_PERSON_FOLLOW_SELECTED ||
        captured/1000U<s->head_floor_ms)return;
    out->tracking=true;out->generation=s->generation;
    out->visual_expires_us=captured+APP_VISUAL_FOLLOW_FRESH_MS*1000ULL;
    const float error=s->center_x-.5f;
    out->yaw_offset_deg=fabsf(error)<.10f?0:fmaxf(-20,fminf(20,error*55));
    const float ratio=s->filtered_size/s->reference_size;
    const int desired=ratio<.83f?1:ratio>1.25f?-1:0;
    if(!desired || (s->direction && desired!=s->direction)) {
        s->direction=0;s->have_episode=false;
    }
    if(desired && !s->have_episode){s->have_episode=true;s->episode_ms=now_ms;s->direction=desired;}
    if(s->have_episode) {
        const uint32_t elapsed=now_ms-s->episode_ms;
        if(elapsed>=PUSH_MS+COAST_MS)s->episode_ms=now_ms;
        else if(elapsed<PUSH_MS)out->thrust_permille=(int16_t)(s->direction*350);
    }
}
