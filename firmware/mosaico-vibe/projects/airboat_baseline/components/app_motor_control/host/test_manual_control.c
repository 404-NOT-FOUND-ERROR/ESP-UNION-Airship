// SPDX-License-Identifier: Apache-2.0
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "app_motor_control_core.h"
#include "app_motor_control_inbox.h"
#include "drv8833_hal.h"

typedef struct { uint16_t output[6]; unsigned writes, fail_write, opens; } fixture_t;
static bool open_hal(void *ctx) { ++((fixture_t *)ctx)->opens; return true; }
static bool stop_hal(void *ctx) { memset(((fixture_t *)ctx)->output, 0, 12); return true; }
static bool write_hal(void *ctx, unsigned pin, uint16_t duty)
{
    fixture_t *f = ctx;
    assert(pin < 6 && duty <= 1000 && (!duty || !f->output[pin ^ 1]));
    if (++f->writes == f->fail_write) return false;
    f->output[pin] = duty;
    return true;
}
static void init(app_motor_control_core_t *c, fixture_t *f, uint32_t now)
{
    memset(f, 0, sizeof(*f));
    assert(app_motor_control_core_init(c, now) == APP_MOTOR_CONTROL_OK);
    app_motor_drv8833_destroy(&c->driver);
    const drv8833_hal_t h = {.context=f, .open=open_hal, .write=write_hal, .stop=stop_hal};
    assert(drv8833_create_with_hal(&h, &c->driver) == APP_MOTOR_DRV8833_OK);
    assert(!f->opens && !f->writes);
}
static void zero(const fixture_t *f) { for (unsigned i=0; i<6; ++i) assert(!f->output[i]); }
static void prepare(app_motor_control_core_t *c)
{
    assert(app_motor_control_core_apply(c, APP_MOTOR_CONTROL_ACTION_MANUAL_PREPARE) == APP_MOTOR_CONTROL_OK);
    assert(c->manual.enabled && !c->bench.enabled);
}
static app_motor_control_manual_command_t packet(const app_motor_control_core_t *c, uint32_t seq)
{
    return (app_motor_control_manual_command_t){.source=APP_MOTOR_CONTROL_SOURCE_TOUCH,
        .epoch=c->manual.epoch, .sequence=seq, .valid_for_ms=250, .axis={100,200,-300}};
}
static void submit(app_motor_control_core_t *c, app_motor_control_manual_command_t *p, uint32_t now)
{
    assert(app_motor_control_core_manual_submit(c,p,now,now) == APP_MOTOR_CONTROL_OK);
    assert(app_motor_control_core_tick(c,now) == APP_MOTOR_CONTROL_OK);
}
static void test_hold_reverse_timeout(void)
{
    app_motor_control_core_t c; fixture_t f; init(&c,&f,0); prepare(&c);
    for (unsigned t=0; t<=1000; t+=50) {
        app_motor_control_manual_command_t p=packet(&c,t/50+1); submit(&c,&p,t);
        assert(f.output[0]==100 && f.output[2]==200 && f.output[5]==300);
    }
    app_motor_control_manual_command_t p=packet(&c,22); p.axis[0]=-100;
    submit(&c,&p,1010); assert(!f.output[0] && !f.output[1]);
    assert(app_motor_control_core_tick(&c,1059)==APP_MOTOR_CONTROL_OK); assert(!f.output[1]);
    assert(app_motor_control_core_tick(&c,1060)==APP_MOTOR_CONTROL_OK); assert(f.output[1]==100);
    assert(app_motor_control_core_tick(&c,1259)==APP_MOTOR_CONTROL_OK); assert(c.manual.enabled);
    assert(app_motor_control_core_tick(&c,1260)==APP_MOTOR_CONTROL_OK);
    zero(&f); assert(!c.manual.enabled && c.manual.timed_out && !c.snapshot.armed);
    app_motor_control_core_deinit(&c);
    puts("manual: sustained full-vector hold, reversal >=50ms and exact 250ms expiry passed");
}
static void test_release_epoch(void)
{
    app_motor_control_core_t c; fixture_t f; init(&c,&f,0); prepare(&c);
    app_motor_control_manual_command_t old=packet(&c,1); submit(&c,&old,0);
    assert(app_motor_control_core_apply(&c,APP_MOTOR_CONTROL_ACTION_MANUAL_RELEASE)==APP_MOTOR_CONTROL_OK);
    zero(&f); assert(c.manual.enabled && c.manual.epoch!=old.epoch);
    assert(f.opens == 1); /* Releasing a pad retains PWM and the shared rail. */
    assert(app_motor_control_core_manual_submit(&c,&old,10,10)==APP_MOTOR_CONTROL_INVALID_STATE);
    app_motor_control_manual_command_t p=packet(&c,1); p.axis[0]=0; p.axis[1]=0;
    submit(&c,&p,10); zero(&f);
    assert(app_motor_control_core_tick(&c,60)==APP_MOTOR_CONTROL_OK);
    assert(f.output[5]==300 && !f.output[0] && !f.output[2]);
    assert(app_motor_control_core_apply(&c,APP_MOTOR_CONTROL_ACTION_DISARM)==APP_MOTOR_CONTROL_OK);
    prepare(&c);
    assert(app_motor_control_core_manual_submit(&c,&p,70,70)==APP_MOTOR_CONTROL_INVALID_STATE);
    zero(&f); app_motor_control_core_deinit(&c);
    puts("manual: release zeros all, renews token, preserves ready; stop/reprepare rejects old token passed");
}
static void test_late_and_wrap(void)
{
    app_motor_control_core_t c; fixture_t f; init(&c,&f,0); prepare(&c);
    app_motor_control_manual_command_t p=packet(&c,1); submit(&c,&p,0); p.sequence=2;
    assert(app_motor_control_core_manual_submit(&c,&p,290,300)==APP_MOTOR_CONTROL_INVALID_STATE);
    zero(&f); assert(c.manual.timed_out && !c.manual.enabled);
    prepare(&c); p=packet(&c,1);
    assert(app_motor_control_core_manual_submit(&c,&p,300,550)==APP_MOTOR_CONTROL_INVALID_STATE);
    zero(&f); app_motor_control_core_deinit(&c);
    init(&c,&f,UINT32_MAX-100U); prepare(&c); p=packet(&c,1);
    submit(&c,&p,UINT32_MAX-100U);
    assert(app_motor_control_core_tick(&c,148)==APP_MOTOR_CONTROL_OK); assert(c.manual.enabled);
    assert(app_motor_control_core_tick(&c,149)==APP_MOTOR_CONTROL_OK); zero(&f); assert(!c.manual.enabled);
    app_motor_control_core_deinit(&c);
    puts("manual: overdue renewal before tick, queue age and owner-clock wrap passed");
}
static void test_order_and_validation(void)
{
    app_motor_control_core_t c; fixture_t f; init(&c,&f,0); prepare(&c);
    app_motor_control_manual_command_t p=packet(&c,2); submit(&c,&p,0);
    assert(app_motor_control_core_manual_submit(&c,&p,10,10)==APP_MOTOR_CONTROL_INVALID_STATE);
    p.sequence=1; assert(app_motor_control_core_manual_submit(&c,&p,10,10)==APP_MOTOR_CONTROL_INVALID_STATE);
    p.sequence=3; p.source=APP_MOTOR_CONTROL_SOURCE_NONE;
    assert(app_motor_control_core_manual_submit(&c,&p,10,10)==APP_MOTOR_CONTROL_INVALID_STATE);
    p.source=APP_MOTOR_CONTROL_SOURCE_TOUCH; p.valid_for_ms=251;
    assert(app_motor_control_core_manual_submit(&c,&p,10,10)==APP_MOTOR_CONTROL_INVALID_ARGUMENT);
    p.valid_for_ms=250; p.axis[0]=1001;
    assert(app_motor_control_core_manual_submit(&c,&p,10,10)==APP_MOTOR_CONTROL_INVALID_ARGUMENT);
    p.axis[0]=100; c.manual.sequence=UINT32_MAX-1U; p.sequence=UINT32_MAX; submit(&c,&p,20);
    p.sequence=1; submit(&c,&p,30); assert(c.manual.sequence==1);
    app_motor_control_core_deinit(&c);
    puts("manual: duplicate/order/source/range/lease validation and sequence wrap passed");
}
static void test_mapping_and_modes(void)
{
    app_motor_control_core_t c; fixture_t f; init(&c,&f,0); prepare(&c);
    app_motor_control_manual_command_t p=packet(&c,1); submit(&c,&p,0);
    app_motor_control_mapping_t m={.mix={{0,-1000,0},{1000,1000,0},{0,0,1000}},
        .minimum={150,0,0},.limit={200,250,300}};
    assert(app_motor_control_core_configure(&c,&m)==APP_MOTOR_CONTROL_OK); zero(&f);
    assert(!c.manual.enabled); prepare(&c);
    p=packet(&c,1); p.axis[1]=50; submit(&c,&p,20);
    assert(app_motor_control_core_tick(&c,70)==APP_MOTOR_CONTROL_OK);
    assert(f.output[1]==150 && f.output[2]==150 && f.output[5]==300);
    p.sequence=2; p.axis[0]=p.axis[1]=1000; submit(&c,&p,80);
    assert(f.output[1]==200 && f.output[2]==250);
    p.sequence=3; memset(p.axis,0,sizeof(p.axis)); submit(&c,&p,90); zero(&f);
    m.limit[0]=1001; assert(app_motor_control_core_configure(&c,&m)==APP_MOTOR_CONTROL_INVALID_ARGUMENT);
    assert(app_motor_control_core_apply(&c,APP_MOTOR_CONTROL_ACTION_BENCH_PREPARE)==APP_MOTOR_CONTROL_OK);
    zero(&f); assert(c.bench.enabled && !c.manual.enabled);
    prepare(&c); assert(!c.bench.enabled);
    app_motor_safety_command_t legacy={.axis={100,100,100}};
    assert(app_motor_control_core_submit(&c,&legacy,100)==APP_MOTOR_CONTROL_INVALID_STATE);
    assert(app_motor_control_core_apply(&c,APP_MOTOR_CONTROL_ACTION_ESTOP)==APP_MOTOR_CONTROL_OK);
    zero(&f); assert(app_motor_control_core_apply(&c,APP_MOTOR_CONTROL_ACTION_MANUAL_PREPARE)==APP_MOTOR_CONTROL_INVALID_STATE);
    assert(app_motor_control_core_apply(&c,APP_MOTOR_CONTROL_ACTION_CLEAR_ESTOP)==APP_MOTOR_CONTROL_OK);
    assert(!c.manual.enabled); app_motor_control_core_deinit(&c);
    puts("manual: mixing/polarity/start duty/clamp, zero stays zero, mutual modes and E-STOP passed");
}
static void test_write_faults(void)
{
    for (unsigned i=1; i<=6; ++i) {
        app_motor_control_core_t c; fixture_t f; init(&c,&f,0); prepare(&c);
        app_motor_control_manual_command_t p=packet(&c,1);
        assert(app_motor_control_core_manual_submit(&c,&p,0,0)==APP_MOTOR_CONTROL_OK);
        f.fail_write=f.writes+i;
        assert(app_motor_control_core_tick(&c,0)==APP_MOTOR_CONTROL_INVALID_STATE);
        zero(&f); assert(c.manual.fault && !c.manual.enabled);
        assert(app_motor_control_core_apply(&c,APP_MOTOR_CONTROL_ACTION_MANUAL_PREPARE)==APP_MOTOR_CONTROL_INVALID_STATE);
        app_motor_control_core_deinit(&c);
    }
    puts("manual: each of six HAL write failures closes all outputs and latches fault passed");
}
static void test_mailbox_priority(void)
{
    app_motor_control_core_t c; fixture_t f; init(&c,&f,0); prepare(&c);
    app_motor_control_inbox_t box; app_motor_control_inbox_init(&box);
    app_motor_control_manual_command_t p=packet(&c,1);
    for (unsigned i=0;i<8;++i) assert(app_motor_control_inbox_post(&box,APP_MOTOR_CONTROL_ACTION_ARM)==APP_MOTOR_CONTROL_OK);
    for (unsigned i=1;i<=100;++i) { p.sequence=i; assert(app_motor_control_inbox_manual(&box,&p,i)==APP_MOTOR_CONTROL_OK); }
    p.sequence=99; assert(app_motor_control_inbox_manual(&box,&p,101)==APP_MOTOR_CONTROL_INVALID_STATE);
    app_motor_control_request_t r; bool priority;
    for (unsigned i=0;i<8;++i) assert(app_motor_control_inbox_take_next(&box,&r,&priority) && !r.is_manual);
    assert(app_motor_control_inbox_take_next(&box,&r,&priority) && r.is_manual && r.manual.sequence==100);
    assert(!app_motor_control_inbox_take_next(&box,&r,&priority));
    p.sequence=101; assert(app_motor_control_inbox_manual(&box,&p,110)==APP_MOTOR_CONTROL_OK);
    assert(app_motor_control_inbox_post(&box,APP_MOTOR_CONTROL_ACTION_DISARM)==APP_MOTOR_CONTROL_OK);
    assert(app_motor_control_inbox_post(&box,APP_MOTOR_CONTROL_ACTION_MANUAL_RELEASE)==APP_MOTOR_CONTROL_INVALID_STATE);
    assert(!box.manual_pending && !box.count);
    assert(app_motor_control_inbox_take_priority(&box,&r) && r.action==APP_MOTOR_CONTROL_ACTION_DISARM);
    assert(app_motor_control_core_apply(&c,r.action)==APP_MOTOR_CONTROL_OK);
    assert(app_motor_control_core_manual_submit(&c,&p,110,110)==APP_MOTOR_CONTROL_INVALID_STATE); zero(&f);
    assert(app_motor_control_inbox_configure(&box,&c.manual.mapping)==APP_MOTOR_CONTROL_OK);
    assert(app_motor_control_inbox_post(&box,APP_MOTOR_CONTROL_ACTION_ESTOP)==APP_MOTOR_CONTROL_OK);
    assert(app_motor_control_inbox_configure(&box,&c.manual.mapping)==APP_MOTOR_CONTROL_INVALID_STATE);
    assert(app_motor_control_inbox_post(&box,APP_MOTOR_CONTROL_ACTION_DISARM)==APP_MOTOR_CONTROL_OK);
    assert(app_motor_control_inbox_take_priority(&box,&r) && r.action==APP_MOTOR_CONTROL_ACTION_ESTOP && !r.is_mapping);
    app_motor_control_core_deinit(&c);
    assert(sizeof(app_motor_control_request_t)<=128);
    puts("manual: latest complete packet, full FIFO, stale dequeue, stop/config/E-STOP priorities passed");
}
static app_motor_control_manual_snapshot_t wait_manual(app_motor_control_handle_t h, bool enabled, bool moving)
{
    app_motor_control_manual_snapshot_t s={0}; ULONGLONG end=GetTickCount64()+1000;
    do { assert(app_motor_control_read_manual(h,&s)==APP_MOTOR_CONTROL_OK);
        if (s.enabled==enabled && s.moving==moving) return s;
        Sleep(2);
    } while(GetTickCount64()<end);
    assert(!"owner snapshot timeout"); return s;
}
static void test_public_owner(void)
{
    app_motor_control_handle_t h=NULL;
    assert(app_motor_control_create(&h)==APP_MOTOR_CONTROL_OK);
    assert(app_motor_control_post(h,APP_MOTOR_CONTROL_ACTION_MANUAL_PREPARE)==APP_MOTOR_CONTROL_OK);
    app_motor_control_manual_snapshot_t s=wait_manual(h,true,false);
    app_motor_control_manual_command_t p={.axis={100,-200,300},.source=APP_MOTOR_CONTROL_SOURCE_TOUCH,
        .epoch=s.epoch,.sequence=1,.valid_for_ms=250};
    for (unsigned i=0;i<12;++i) {
        p.sequence=i+1; assert(app_motor_control_manual_submit(h,&p)==APP_MOTOR_CONTROL_OK); Sleep(50);
    }
    s=wait_manual(h,true,true); assert(s.applied_motor[0].input_a_permille==100 && s.applied_motor[1].input_b_permille==200 && s.applied_motor[2].input_a_permille==300);
    assert(app_motor_control_post(h,APP_MOTOR_CONTROL_ACTION_MANUAL_RELEASE)==APP_MOTOR_CONTROL_OK);
    s=wait_manual(h,true,false); assert(s.epoch!=p.epoch);
    assert(app_motor_control_manual_submit(h,&p)==APP_MOTOR_CONTROL_OK); Sleep(30);
    s=wait_manual(h,true,false); assert(s.rejected_requests);
    p.epoch=s.epoch; p.sequence=1;
    assert(app_motor_control_manual_submit(h,&p)==APP_MOTOR_CONTROL_OK); wait_manual(h,true,true);
    s=wait_manual(h,false,false); assert(s.timed_out);
    assert(app_motor_control_manual_configure(h,&s.mapping)==APP_MOTOR_CONTROL_OK); Sleep(30);
    assert(app_motor_control_post(h,APP_MOTOR_CONTROL_ACTION_ESTOP)==APP_MOTOR_CONTROL_OK); Sleep(30);
    assert(app_motor_control_post(h,APP_MOTOR_CONTROL_ACTION_MANUAL_PREPARE)==APP_MOTOR_CONTROL_OK); Sleep(30);
    wait_manual(h,false,false);
    assert(app_motor_control_destroy(&h)==APP_MOTOR_CONTROL_OK && !h);
    puts("manual: public PC task continuous hold, release, old token, idle timeout, configure and E-STOP passed");
}
static void test_full_power(void)
{
    app_motor_control_core_t c; fixture_t f; init(&c,&f,0); prepare(&c);
    app_motor_control_manual_command_t p=packet(&c,1);
    p.axis[0]=1000; p.axis[1]=-1000; p.axis[2]=1000;
    submit(&c,&p,0);
    assert(f.output[0]==1000 && f.output[3]==1000 && f.output[4]==1000);
    p.sequence=2; p.axis[0]=-1000; p.axis[1]=1000; p.axis[2]=-1000;
    submit(&c,&p,10); zero(&f);
    assert(app_motor_control_core_tick(&c,59)==APP_MOTOR_CONTROL_OK); zero(&f);
    assert(app_motor_control_core_tick(&c,60)==APP_MOTOR_CONTROL_OK);
    assert(f.output[1]==1000 && f.output[2]==1000 && f.output[5]==1000);
    assert(app_motor_control_core_tick(&c,260)==APP_MOTOR_CONTROL_OK);
    zero(&f); assert(!c.manual.enabled && c.manual.timed_out);
    prepare(&c); p=packet(&c,1); p.axis[0]=1000; submit(&c,&p,270);
    assert(app_motor_control_core_apply(&c,APP_MOTOR_CONTROL_ACTION_ESTOP)==APP_MOTOR_CONTROL_OK);
    zero(&f); assert(!c.manual.enabled);
    app_motor_control_core_deinit(&c);
    puts("manual: three full-power channels, 50ms reversal, expiry and E-STOP passed");
}

int main(void)
{
    test_hold_reverse_timeout(); test_release_epoch(); test_late_and_wrap(); test_order_and_validation();
    test_mapping_and_modes(); test_write_faults(); test_mailbox_priority(); test_public_owner(); test_full_power();
    puts("manual control: 9 test groups passed (injected HAL + real public owner)");
    return 0;
}
