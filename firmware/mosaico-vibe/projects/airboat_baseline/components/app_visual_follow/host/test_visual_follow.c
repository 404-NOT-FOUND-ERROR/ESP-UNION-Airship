// SPDX-License-Identifier: Apache-2.0
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "app_visual_follow.h"
#include <assert.h>
#include <stdio.h>
static app_visual_follow_t s;
static app_visual_follow_output_t out;
static uint64_t stamp;
static unsigned seq;
static void box(int x,int y,int width)
{
    stamp+=200000;
    const app_person_follow_rect_t b={x-width/2,y-60,x+width/2,y+60};
    app_visual_follow_update(&s,1,++seq,stamp,200,320,&b,1,stamp+10000,&out);
}
int main(void)
{
    app_visual_follow_start(&s);stamp=6000000;
    box(100,160,50);assert(!out.tracking);
    const app_person_follow_rect_t first={75,100,125,220};
    app_visual_follow_update(&s,1,seq,stamp,200,320,&first,1,stamp+50000,&out);
    assert(!out.tracking); /* Polling one acquired frame cannot supply three observations. */
    box(100,160,50);box(100,160,50);
    assert(out.tracking && !out.thrust_permille && !out.yaw_offset_deg);
    box(115,155,48);box(130,150,46);assert(out.tracking && out.yaw_offset_deg>0);
    for(unsigned i=0;i<6;++i)box(130,150,36);
    assert(out.thrust_permille>0);
    stamp+=2400000; /* Explicit reacquire cannot renew old frame timestamps. */
    app_visual_follow_update(&s,1,seq,stamp-2400000,200,320,NULL,0,stamp,&out);
    assert(!out.tracking && !out.thrust_permille && s.state==APP_VISUAL_LOST);
    box(100,160,50);assert(!out.tracking);
    app_visual_follow_start(&s);seq=0;stamp=6000000;
    box(100,160,50);box(100,160,50);box(100,160,50);
    for(unsigned i=0;i<4;++i)box(100,140,42);
    box(100,115,38);box(100,105,36);
    assert(out.head_request && out.head_degrees==10 && !out.thrust_permille);
    app_visual_follow_head_settled(&s,(uint32_t)(stamp/1000)+1600);stamp+=1700000;
    box(100,160,36);box(100,160,36);box(100,160,36);
    assert(out.tracking && out.thrust_permille>0 && !out.head_request);
    app_visual_follow_start(&s);seq=0;stamp=10000000;
    const app_person_follow_rect_t b={75,100,125,220};
    /* Replay measured full-frame latency, without replacing capture time with
     * completion time. The previous capture remains under its 1500ms bound. */
    for(unsigned i=0;i<20;++i) {
        stamp+=400000;
        app_visual_follow_update(&s,1,++seq,stamp-800000,200,320,&b,1,stamp,&out);
        if(i>=2)assert(out.tracking && s.state==APP_VISUAL_TRACK);
        app_visual_follow_update(&s,1,seq,stamp-800000,200,320,&b,1,stamp+390000,&out);
        if(i>=2)assert(out.tracking && s.state==APP_VISUAL_TRACK);
    }
    app_visual_follow_update(&s,1,++seq,stamp,200,320,NULL,1,stamp,&out);
    assert(!out.tracking && s.state==APP_VISUAL_LOST);
    app_visual_follow_start(&s);seq=0;stamp=6000000;
    box(100,160,50);box(100,160,50);box(100,160,50);
    box(100,180,54);box(100,200,60);
    for(unsigned i=0;i<5 && !out.head_request;++i)box(100,215,68);
    assert(out.head_request && out.head_degrees== -10 && !out.thrust_permille);
    app_visual_follow_head_settled(&s,(uint32_t)(stamp/1000)+1600);stamp+=1700000;
    box(100,160,68);box(100,160,68);box(100,160,68);
    assert(out.tracking && out.thrust_permille<0);
    app_visual_follow_start(&s);seq=0;stamp=6000000;
    box(100,160,50);box(100,160,50);box(100,160,50);
    s.head_degrees=10; /* A previous away-from-hull step is already held. */
    s.last_head_ms=(uint32_t)(stamp/1000U)-6000U;
    /* Walk the target smoothly toward the camera. A single large box jump is
     * deliberately rejected by the person tracker as an identity change. */
    for(unsigned i=1;i<=10 && !out.head_request;++i)
        box(100,160+(int)i*8,50+(int)i*4);
    if(!out.head_request || out.head_degrees!=0 || out.thrust_permille)
        fprintf(stderr,"head crossing: request=%u degrees=%d thrust=%d state=%u filtered=%.3f ref=%.3f y=%.3f age=%u\n",
            out.head_request,out.head_degrees,out.thrust_permille,(unsigned)s.state,
            s.filtered_size,s.reference_size,s.center_y,(unsigned)(stamp/1000U-s.last_head_ms));
    assert(out.head_request && out.head_degrees==0 && !out.thrust_permille);
    puts("PASS lock, yaw, advance/retreat, stale/invalid stop, tilt-first, distinct post-settle frames and measured capture-age replay");
    return 0;
}
