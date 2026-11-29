// SPDX-License-Identifier: Apache-2.0
#include "app_body_choreography.h"
#include <math.h>
#include <string.h>

#define ATTITUDE_FRESH_US 100000ULL
#define HEIGHT_FRESH_US 350000ULL
#define EPISODE_LIMIT_US 90000000ULL
#define TURN_LIMIT_US 25000000ULL
#define RISE_LIMIT_US 30000000ULL
#define ARRIVAL_STABLE_US 600000ULL
#define YAW_TOLERANCE_DEG 4.0f
#define YAW_SETTLED_DPS 4.0f
#define HEIGHT_TOLERANCE_CM 6.0f
#define HEIGHT_SETTLED_CM_S 5.0f

typedef enum { REST, TURN, RISE } kind_t;
typedef struct { kind_t kind; float value; uint16_t hold_ms; const char *face; } step_t;
static const step_t look[] = {
    {REST,0,650,"question"}, {TURN,-30,2000,"look_left"},
    {TURN,30,2000,"look_right"}, {TURN,0,1200,"happy"}, {REST,0,1000,"relaxed"}
};
static const step_t sway[] = {
    {REST,0,650,"happy"}, {TURN,-25,900,"beat_swing"},
    {TURN,35,1200,"funny"}, {TURN,-15,900,"winking"}, {TURN,0,1600,"confident"}
};
static const step_t bubble[] = {
    {REST,0,650,"surprised"}, {RISE,25,1500,"happy"},
    {TURN,15,1200,"confident"}, {RISE,0,1500,"relaxed"}, {TURN,0,1200,"loving"}
};
static const step_t peek[] = {
    {REST,0,650,"angry"}, {TURN,40,3000,"angry"},
    {TURN,20,2000,"silly"}, {TURN,0,1600,"winking"}
};
static const step_t *steps(app_body_act_t action, unsigned *count)
{
#define SELECT(a) do { *count=sizeof(a)/sizeof(a[0]); return a; } while(0)
    switch(action) {
    case APP_BODY_ACT_LOOK: SELECT(look);
    case APP_BODY_ACT_SWAY: SELECT(sway);
    case APP_BODY_ACT_BUBBLE: SELECT(bubble);
    case APP_BODY_ACT_PEEK: SELECT(peek);
    default: *count=0;return NULL;
    }
#undef SELECT
}
static float wrap(float degrees)
{ if(degrees>180)degrees-=360; if(degrees< -180)degrees+=360; return degrees; }
static bool fresh_height(const app_body_act_input_t *in,uint64_t now)
{
    return in->height_valid && in->height_sample_us && in->height_sample_us<=now &&
        now-in->height_sample_us<HEIGHT_FRESH_US && isfinite(in->height_cm) &&
        isfinite(in->vertical_speed_cm_s) && fabsf(in->vertical_speed_cm_s)<300;
}
static bool fresh(const app_body_act_input_t *in,uint64_t now)
{
    if(!in || !in->allowed || !in->attitude)return false;
    const app_flight_snapshot_t *a=in->attitude;
    if(!a->valid || !a->heading_valid || a->state!=APP_FLIGHT_READY || !a->epoch ||
        !a->timestamp_us || a->timestamp_us>now || now-a->timestamp_us>=ATTITUDE_FRESH_US ||
        !isfinite(a->yaw_deg) || fabsf(a->yaw_deg)>180 ||
        !isfinite(a->roll_deg) || fabsf(a->roll_deg)>25 ||
        !isfinite(a->pitch_deg) || fabsf(a->pitch_deg)>25 ||
        !isfinite(a->yaw_rate_dps) || fabsf(a->yaw_rate_dps)>45)return false;
    for(unsigned axis=0;axis<3;++axis)
        if(!isfinite(a->gyro_body_dps[axis]) || fabsf(a->gyro_body_dps[axis])>45)return false;
    return true;
}
static void finish(app_body_choreography_t *s,app_body_act_state_t state)
{
    s->view.state=state;
    s->view.active=s->view.yaw_enabled=s->view.height_enabled=false;
    s->view.emote=state==APP_BODY_ACT_COMPLETE?"happy":"confused";
}
static void enter(app_body_choreography_t *s,const step_t *step,uint64_t now)
{
    s->stage_us=now;s->stable_us=0;s->last_arrival_sample_us=0;
    s->view.yaw_enabled=step->kind!=REST;
    if(step->kind==TURN)s->view.yaw_deg=wrap(s->anchor_yaw+step->value*s->direction);
    if(step->kind==RISE) {
        s->view.height_enabled=true;s->view.height_cm=s->anchor_height+step->value;
        s->view.yaw_deg=s->anchor_yaw;
    }
    s->view.emote=step->face;
    if(s->direction<0 && s->view.action==APP_BODY_ACT_LOOK) {
        if(!strcmp(step->face,"look_left"))s->view.emote="look_right";
        else if(!strcmp(step->face,"look_right"))s->view.emote="look_left";
    }
}
bool app_body_choreography_start(app_body_choreography_t *s,app_body_act_t action,bool mirror,
    const app_body_act_input_t *in,uint64_t now)
{
    if(!s)return false;
    memset(s,0,sizeof(*s));s->view.action=action;
    if(action<0 || action>=APP_BODY_ACT_COUNT || !fresh(in,now) ||
        (action==APP_BODY_ACT_BUBBLE && !fresh_height(in,now))) {finish(s,APP_BODY_ACT_DATA);return false;}
    unsigned count;const step_t *program=steps(action,&count);
    s->view.state=APP_BODY_ACT_RUNNING;s->view.active=true;
    s->direction=mirror?-1:1;s->flight_epoch=in->attitude->epoch;
    s->started_us=s->last_us=now;s->anchor_yaw=in->attitude->yaw_deg;
    s->anchor_height=in->height_cm;enter(s,program,now);return true;
}
void app_body_choreography_cancel(app_body_choreography_t *s)
{if(s && s->view.state!=APP_BODY_ACT_IDLE)finish(s,APP_BODY_ACT_CANCELLED);}
void app_body_choreography_tick(app_body_choreography_t *s,const app_body_act_input_t *in,uint64_t now)
{
    if(!s || !s->view.active)return;
    if(now<s->last_us || now-s->last_us>=150000ULL || !fresh(in,now) ||
        in->attitude->epoch!=s->flight_epoch ||
        (s->view.action==APP_BODY_ACT_BUBBLE && !fresh_height(in,now))) {
        finish(s,APP_BODY_ACT_DATA);return;
    }
    s->last_us=now;
    unsigned count;const step_t *program=steps(s->view.action,&count);
    const step_t *step=program+s->view.stage;
    if(now-s->started_us>=EPISODE_LIMIT_US || now-s->stage_us>=
        (step->kind==RISE?RISE_LIMIT_US:TURN_LIMIT_US)) {finish(s,APP_BODY_ACT_TIMEOUT);return;}
    bool done=step->kind==REST && now-s->stage_us>=(uint64_t)step->hold_ms*1000U;
    if(step->kind!=REST) {
        const app_flight_snapshot_t *a=in->attitude;
        bool arrived=fabsf(wrap(s->view.yaw_deg-a->yaw_deg))<=YAW_TOLERANCE_DEG &&
            fabsf(a->yaw_rate_dps)<=YAW_SETTLED_DPS;
        uint64_t sample=a->timestamp_us;
        if(s->view.height_enabled) {
            arrived=arrived && fabsf(s->view.height_cm-in->height_cm)<=HEIGHT_TOLERANCE_CM &&
                fabsf(in->vertical_speed_cm_s)<=HEIGHT_SETTLED_CM_S;
            if(step->kind==RISE)sample=in->height_sample_us;
        }
        if(!arrived)s->stable_us=0;
        else if(sample!=s->last_arrival_sample_us) {
            if(!s->stable_us)s->stable_us=now;
            done=now-s->stable_us>=ARRIVAL_STABLE_US+(uint64_t)step->hold_ms*1000U;
        }
        s->last_arrival_sample_us=sample;
    }
    if(done) {
        if(++s->view.stage>=count)finish(s,APP_BODY_ACT_COMPLETE);
        else enter(s,program+s->view.stage,now);
    }
}
