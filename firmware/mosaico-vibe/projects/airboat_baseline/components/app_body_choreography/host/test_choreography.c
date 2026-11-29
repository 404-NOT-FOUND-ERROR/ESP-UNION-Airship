// SPDX-License-Identifier: Apache-2.0
#include "app_body_choreography.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
static app_body_choreography_t s;
static app_flight_snapshot_t a;
static app_body_act_input_t in;
static uint64_t now;
static void reset(void)
{
    memset(&s,0,sizeof(s));now=1000000;
    a=(app_flight_snapshot_t){.valid=true,.heading_valid=true,.state=APP_FLIGHT_READY,
        .epoch=7,.timestamp_us=now,.yaw_deg=170};
    in=(app_body_act_input_t){.allowed=true,.attitude=&a,.height_valid=true,
        .height_sample_us=now,.height_cm=100};
}
static void tick(bool follow)
{
    now+=20000;a.timestamp_us=now;in.height_sample_us=now;
    if(follow) {a.yaw_deg=s.view.yaw_deg;in.height_cm=s.view.height_cm;}
    app_body_choreography_tick(&s,&in,now);
}
int main(void)
{
    for(unsigned id=0;id<APP_BODY_ACT_COUNT;++id) {
        reset();assert(app_body_choreography_start(&s,(app_body_act_t)id,false,&in,now));
        while(s.view.stage==0)tick(false);
        const uint8_t stage=s.view.stage;
        for(unsigned i=0;i<400;++i)tick(false);
        assert(s.view.active && s.view.stage==stage); /* 8 seconds isn't arrival. */
        for(unsigned i=0;i<3000 && s.view.active;++i)tick(true);
        assert(s.view.state==APP_BODY_ACT_COMPLETE && !s.view.active && !s.view.height_enabled);
    }
    puts("PASS four programs wait beyond old durations and complete only with measured settled goals");
    reset();assert(app_body_choreography_start(&s,APP_BODY_ACT_LOOK,false,&in,now));
    while(s.view.stage==0)tick(false);
    assert(fabsf(s.view.yaw_deg-140)<.01f);
    for(unsigned i=0;i<100;++i) {a.yaw_deg=s.view.yaw_deg;a.yaw_rate_dps=9;tick(false);}
    assert(!s.stable_us && s.view.stage==1);
    a.yaw_rate_dps=0;for(unsigned i=0;i<80;++i)tick(true);
    a.yaw_deg=100;tick(false);assert(!s.stable_us);
    for(unsigned i=0;i<100;++i)tick(true);assert(s.view.stage==1);
    for(unsigned i=0;i<40;++i)tick(true);assert(s.view.stage==2 && s.view.yaw_deg== -160);
    puts("PASS crossing +/-180, rate settling and disturbance reset the dwell window");
    reset();assert(app_body_choreography_start(&s,APP_BODY_ACT_PEEK,true,&in,now));
    while(s.view.stage==0)tick(false);assert(s.view.yaw_deg==130);
    app_body_choreography_cancel(&s);tick(true);assert(s.view.state==APP_BODY_ACT_CANCELLED);
    puts("PASS mirrored turn and cancelled performance never resumes");
    reset();assert(app_body_choreography_start(&s,APP_BODY_ACT_LOOK,false,&in,now));
    while(s.view.stage==0)tick(false);
    for(unsigned i=0;i<1300 && s.view.active;++i)tick(false);
    assert(s.view.state==APP_BODY_ACT_TIMEOUT && !s.view.active && s.view.stage==1);
    puts("PASS stalled/tether-blocked turn times out without skipping or claiming arrival");
    reset();assert(app_body_choreography_start(&s,APP_BODY_ACT_LOOK,false,&in,now));
    now+=150000;a.timestamp_us=now;app_body_choreography_tick(&s,&in,now);
    assert(s.view.state==APP_BODY_ACT_DATA);
    reset();assert(app_body_choreography_start(&s,APP_BODY_ACT_LOOK,false,&in,now));
    ++a.epoch;tick(true);assert(s.view.state==APP_BODY_ACT_DATA);
    reset();in.height_valid=false;assert(!app_body_choreography_start(&s,APP_BODY_ACT_BUBBLE,false,&in,now));
    reset();assert(app_body_choreography_start(&s,APP_BODY_ACT_BUBBLE,false,&in,now));
    in.height_valid=false;tick(false);assert(s.view.state==APP_BODY_ACT_DATA);
    puts("PASS owner heartbeat, estimator epoch and mandatory pressure freshness fail closed");
    reset();assert(app_body_choreography_start(&s,APP_BODY_ACT_LOOK,false,&in,now));
    while(s.view.stage==0)tick(false);a.yaw_deg=s.view.yaw_deg;
    a.timestamp_us=now;
    for(unsigned i=0;i<4;++i){now+=24000;app_body_choreography_tick(&s,&in,now);}
    assert(s.view.stage==1);now+=5000;app_body_choreography_tick(&s,&in,now);
    assert(s.view.state==APP_BODY_ACT_DATA);
    puts("PASS rereading a frozen pose cannot count as fresh arrival evidence");
    return 0;
}
