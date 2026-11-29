// SPDX-License-Identifier: Apache-2.0
#include "app_csi_diag.h"
#include "app_csi_dock.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static unsigned checks;
#define CHECK(x) do {assert(x); ++checks;} while(0)
static app_csi_dock_input_t good(uint64_t now)
{
    return (app_csi_dock_input_t){.evidence_ms=now,.link_epoch=1,.motion_epoch=1,
        .indoor_dock=true,.stationary=true,.head_locked=true,.online=true,.owner_idle=true};
}
static void start(app_csi_dock_t *s, app_csi_dock_input_t *i)
{
    app_csi_dock_config_t c=app_csi_dock_defaults();
    CHECK(app_csi_dock_init(s,&c));
    *i=good(100);
    CHECK(!app_csi_dock_step(s,100,i).request_start);
    CHECK(app_csi_dock_arm(s,100,60000));
    CHECK(!app_csi_dock_arm(s,100,60000));
    CHECK(app_csi_dock_step(s,100,i).phase==APP_CSI_DOCK_SETTLING);
    *i=good(2099);
    CHECK(!app_csi_dock_step(s,2099,i).request_start);
    *i=good(2100);
    CHECK(app_csi_dock_step(s,2100,i).request_start);
}
static void observe(app_csi_dock_t *s, app_csi_dock_input_t *i)
{
    start(s,i);
    *i=good(2150); i->capture_on=true; i->owner_idle=false; i->capture_run=1;
    CHECK(app_csi_dock_step(s,2150,i).phase==APP_CSI_DOCK_BASELINE);
    i->evidence_ms=2200; i->last_frame_ms=2200;
    CHECK(!app_csi_dock_step(s,2200,i).observation_ready);
    i->evidence_ms=2250; i->last_frame_ms=2250; i->baseline_ready=true;
    CHECK(app_csi_dock_step(s,2250,i).observation_ready);
}
static void diagnostics(void)
{
    app_csi_diag_t s; app_csi_diag_init(&s);
    app_csi_diag_view_t v;
    app_csi_diag_read(&s,&v); CHECK(!v.callbacks);
    app_csi_diag_receive(&s,false,true,0,true,128,0);
    app_csi_diag_receive(&s,true,false,0,false,0,0);
    app_csi_diag_receive(&s,true,true,1,true,640,3);
    app_csi_diag_receive(&s,true,true,0,false,0,0);
    app_csi_diag_receive(&s,true,true,0,true,64,0);
    app_csi_diag_status_request(&s);
    app_csi_diag_read(&s,&v);
    CHECK(v.callbacks==5 && v.admitted==4 && v.gate_closed==1);
    CHECK(v.null_info==1 && v.rx_error==1 && v.empty_payload==1 && v.oversize==1);
    CHECK(v.min_length==64 && v.max_length==640 && v.format_zero==3 && v.format_other==1);
    CHECK(v.status_requests==1);
    char line[768];
    CHECK(app_csi_diag_json(&v,line,sizeof(line))==strlen(line));
    CHECK(strstr(line,"\"schema\":\"airboat.csi.diag.v1\""));
    CHECK(!app_csi_diag_json(&v,line,16) && !line[0]);
    app_csi_diag_init(&s); app_csi_diag_read(&s,&v);
    CHECK(!v.callbacks && !v.status_requests && !v.min_length);
}
static void gates(void)
{
    for(unsigned gate=0;gate<9;gate++) {
        app_csi_dock_t s; app_csi_dock_input_t i; observe(&s,&i);
        i.evidence_ms=2300;
        switch(gate) {
        case 0: i.indoor_dock=false; break;
        case 1: i.stationary=false; break;
        case 2: i.head_locked=false; break;
        case 3: i.online=false; break;
        case 4: i.propulsion_prepared=true; break;
        case 5: i.interaction_busy=true; break;
        case 6: i.evidence_ms=0; break;
        case 7: i.evidence_ms=2301; break;
        case 8: i.link_epoch++; break;
        }
        app_csi_dock_output_t o=app_csi_dock_step(&s,2300,&i);
        CHECK(o.request_stop && o.reset_baseline && !o.observation_ready);
        i.capture_on=false; /* driver stop still pending */
        i.evidence_ms=2350;
        CHECK(app_csi_dock_step(&s,2350,&i).request_stop);
        i.owner_idle=true; i.evidence_ms=2400;
        CHECK(!app_csi_dock_step(&s,2400,&i).request_start);
    }
}
static void timeouts(void)
{
    app_csi_dock_t s; app_csi_dock_input_t i;
    start(&s,&i);
    i.evidence_ms=5100;
    CHECK(app_csi_dock_step(&s,5100,&i).reason==APP_CSI_DOCK_REASON_START_TIMEOUT);
    i.evidence_ms=5150;
    CHECK(app_csi_dock_step(&s,5150,&i).phase==APP_CSI_DOCK_COOLDOWN);
    i.evidence_ms=10150;
    CHECK(app_csi_dock_step(&s,10150,&i).phase==APP_CSI_DOCK_SETTLING);
    observe(&s,&i);
    i.evidence_ms=2800;
    CHECK(app_csi_dock_step(&s,2800,&i).reason==APP_CSI_DOCK_REASON_DATA_GAP);
    observe(&s,&i);
    i.evidence_ms=17150; i.last_frame_ms=17150;
    CHECK(app_csi_dock_step(&s,17150,&i).reason==APP_CSI_DOCK_REASON_WINDOW);
    observe(&s,&i);
    i.evidence_ms=60100; i.last_frame_ms=60100;
    CHECK(app_csi_dock_step(&s,60100,&i).reason==APP_CSI_DOCK_REASON_BUDGET);
    CHECK(!app_csi_dock_arm(&s,60100,60000));
    i.capture_on=false; i.owner_idle=true; i.evidence_ms=60150;
    CHECK(app_csi_dock_step(&s,60150,&i).phase==APP_CSI_DOCK_EXPIRED);
    CHECK(app_csi_dock_arm(&s,60150,60000));
    observe(&s,&i);
    app_csi_dock_disarm(&s);
    CHECK(app_csi_dock_step(&s,2250,&i).request_stop);
    CHECK(app_csi_dock_step(&s,2200,&i).request_stop);
}
static void pending_cancel_and_old_frames(void)
{
    app_csi_dock_t s; app_csi_dock_input_t i;
    start(&s,&i); i.indoor_dock=false; i.evidence_ms=2150;
    CHECK(app_csi_dock_step(&s,2150,&i).request_stop);
    i.capture_on=true; i.owner_idle=false; i.capture_run=1; i.evidence_ms=2200;
    CHECK(app_csi_dock_step(&s,2200,&i).request_stop);
    i.capture_on=false; i.owner_idle=true; i.evidence_ms=2250;
    CHECK(app_csi_dock_step(&s,2250,&i).phase==APP_CSI_DOCK_OFF);
    start(&s,&i);
    i.capture_on=true; i.owner_idle=false; i.capture_run=1; i.evidence_ms=2150;
    CHECK(app_csi_dock_step(&s,2150,&i).phase==APP_CSI_DOCK_BASELINE);
    i.evidence_ms=2200; i.baseline_ready=true; i.last_frame_ms=2100;
    CHECK(!app_csi_dock_step(&s,2200,&i).observation_ready);
    i.last_frame_ms=2201;
    CHECK(!app_csi_dock_step(&s,2200,&i).observation_ready);
    CHECK(app_csi_dock_step(&s,2250,NULL).request_stop);
    app_csi_dock_config_t c=app_csi_dock_defaults(); c.still_ms=0;
    CHECK(!app_csi_dock_init(&s,&c));
}
static void randomized_gates(void)
{
    app_csi_dock_t s;
    app_csi_dock_config_t config=app_csi_dock_defaults();
    CHECK(app_csi_dock_init(&s,&config));
    CHECK(app_csi_dock_arm(&s,100,120000));
    uint32_t random=13579,run=0;
    bool capture=false;
    for(uint64_t now=100;now<120100;now+=50) {
        random=random*1664525U+1013904223U;
        app_csi_dock_input_t i=good(now);
        i.indoor_dock=(random&31U)!=0;
        i.stationary=(random&63U)!=1;
        i.propulsion_prepared=(random&127U)==2;
        i.interaction_busy=(random&127U)==3;
        i.capture_on=capture; i.owner_idle=!capture; i.capture_run=run;
        i.baseline_ready=(random&15U)!=4; i.last_frame_ms=now;
        const app_csi_dock_output_t o=app_csi_dock_step(&s,now,&i);
        CHECK(!(o.request_start && o.request_stop));
        if (o.observation_ready) {
            CHECK(i.indoor_dock && i.stationary && !i.propulsion_prepared &&
                !i.interaction_busy && i.capture_on && i.baseline_ready && s.armed);
        }
        if(o.request_stop) capture=false;
        else if(o.request_start && !capture) {capture=true; ++run;}
    }
}
int main(void)
{
    diagnostics(); gates(); timeouts(); pending_cancel_and_old_frames(); randomized_gates();
    printf("PASS CSI runtime: %u assertions; gates, async ack, counters and bounded windows\n",checks);
}
