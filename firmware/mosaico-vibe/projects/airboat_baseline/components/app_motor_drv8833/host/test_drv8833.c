// SPDX-License-Identifier: Apache-2.0
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "drv8833_hal.h"
#include "app_motor_control_core.h"
#include "app_motor_control_inbox.h"

typedef struct {
    uint16_t output[APP_MOTOR_DRV8833_INPUT_COUNT];
    unsigned opens, writes, stops, fail_write;
    bool fail_open, fail_stop;
} fixture_t;

static bool open_hal(void *ctx)
{
    fixture_t *f = ctx; ++f->opens;
    return !f->fail_open;
}
static bool write_hal(void *ctx, unsigned input, uint16_t duty)
{
    fixture_t *f = ctx; ++f->writes;
    assert(input < APP_MOTOR_DRV8833_INPUT_COUNT);
    assert(!duty || !f->output[input ^ 1U]);
    if (f->writes == f->fail_write) return false;
    f->output[input] = duty;
    return true;
}
static bool stop_hal(void *ctx)
{
    fixture_t *f = ctx; ++f->stops;
    memset(f->output, 0, sizeof(f->output));
    return !f->fail_stop;
}
static app_motor_drv8833_handle_t driver(fixture_t *f)
{
    const drv8833_hal_t hal = { .context=f, .open=open_hal, .write=write_hal, .stop=stop_hal };
    app_motor_drv8833_handle_t d = NULL;
    assert(drv8833_create_with_hal(&hal,&d)==APP_MOTOR_DRV8833_OK);
    assert(!f->opens && !f->writes && !f->stops);
    return d;
}
static app_motor_output_gate_plan_t plan(uint16_t a,uint16_t b)
{
    app_motor_output_gate_plan_t p = {.outputs_allowed=true};
    p.motor[0]=(app_motor_safety_motor_output_t){a,b};
    return p;
}
static void test_driver(void)
{
    fixture_t f={0}; app_motor_drv8833_handle_t d=driver(&f);
    assert(app_motor_drv8833_stop(d)==APP_MOTOR_DRV8833_OK && !f.stops);
    assert(app_motor_drv8833_start(d)==APP_MOTOR_DRV8833_OK);
    app_motor_output_gate_plan_t p=plan(100,0);
    assert(app_motor_drv8833_apply(d,&p)==APP_MOTOR_DRV8833_OK && f.output[0]==100);
    p=plan(0,300);
    assert(app_motor_drv8833_apply(d,&p)==APP_MOTOR_DRV8833_OK && f.output[1]==300);
    p=plan(200,0);
    assert(app_motor_drv8833_apply(d,&p)==APP_MOTOR_DRV8833_OK && f.output[0]==200);
    assert(app_motor_drv8833_stop(d)==APP_MOTOR_DRV8833_OK);
    assert(!f.output[0] && !f.output[1]);
    assert(app_motor_drv8833_start(d)==APP_MOTOR_DRV8833_OK);
    app_motor_drv8833_destroy(&d); assert(!d);
    puts("DRV8833: inert boot, both directions, break-before-make and lifecycle passed");
}
static void test_faults(void)
{
    for (unsigned failure=0; failure<4; ++failure) {
        fixture_t f={0}; app_motor_drv8833_handle_t d=driver(&f);
        if (failure==0) f.fail_open=true;
        if (failure==1) f.fail_stop=true;
        const app_motor_drv8833_result_t started=app_motor_drv8833_start(d);
        if (failure<2) assert(started==APP_MOTOR_DRV8833_IO_ERROR);
        else {
            assert(started==APP_MOTOR_DRV8833_OK);
            f.fail_write=failure-1;
            app_motor_output_gate_plan_t p=plan(200,0);
            assert(app_motor_drv8833_apply(d,&p)==APP_MOTOR_DRV8833_IO_ERROR);
            assert(f.writes==failure-1); /* inactive-leg failure never writes the active leg */
        }
        assert(!f.output[0] && !f.output[1] && f.stops);
        f.fail_open=f.fail_stop=false; f.fail_write=0;
        assert(app_motor_drv8833_start(d)==APP_MOTOR_DRV8833_INVALID_STATE);
        app_motor_drv8833_destroy(&d);
    }
    for (unsigned invalid=0; invalid<4; ++invalid) {
        fixture_t f={0}; app_motor_drv8833_handle_t d=driver(&f);
        assert(app_motor_drv8833_start(d)==APP_MOTOR_DRV8833_OK);
        app_motor_output_gate_plan_t p=plan(200,0);
        assert(app_motor_drv8833_apply(d,&p)==APP_MOTOR_DRV8833_OK);
        if (invalid==0) p.motor[0].input_b_permille=100;
        if (invalid==1) p.motor[0].input_a_permille=1001;
        if (invalid==2) p.motor[2].input_b_permille=1001;
        if (invalid==3) p.outputs_allowed=false;
        assert(app_motor_drv8833_apply(d,&p)==APP_MOTOR_DRV8833_INVALID_ARGUMENT);
        assert(!f.output[0] && !f.output[1]);
        app_motor_drv8833_destroy(&d);
    }
    puts("DRV8833: partial-open/write/stop faults and malformed plans all stop and latch");
}
static void core_init(app_motor_control_core_t *c, fixture_t *f,uint32_t now)
{
    assert(app_motor_control_core_init(c,now)==APP_MOTOR_CONTROL_OK);
    app_motor_drv8833_destroy(&c->driver);
    c->driver=driver(f);
}
static void tick(app_motor_control_core_t *c,uint32_t now)
{
    assert(app_motor_control_core_tick(c,now)==APP_MOTOR_CONTROL_OK);
    assert(!c->snapshot.motor[1].input_a_permille && !c->snapshot.motor[1].input_b_permille);
    assert(!c->snapshot.motor[2].input_a_permille && !c->snapshot.motor[2].input_b_permille);
}
static void test_pulse_timing(void)
{
    fixture_t f={0}; app_motor_control_core_t c;
    core_init(&c,&f,1000);
    assert(app_motor_control_core_pulse(&c,100,1000,1000)==APP_MOTOR_CONTROL_INVALID_STATE);
    assert(app_motor_control_core_apply(&c,APP_MOTOR_CONTROL_ACTION_BENCH_PREPARE)==APP_MOTOR_CONTROL_OK);
    tick(&c,1000); assert(c.bench.enabled && !f.output[0] && !f.output[1]);
    assert(app_motor_control_core_pulse(&c,200,1000,1000)==APP_MOTOR_CONTROL_OK);
    tick(&c,1000); assert(f.output[0]==200 && c.bench.remaining_ms==200);
    assert(app_motor_control_core_pulse(&c,-300,1100,1100)==APP_MOTOR_CONTROL_INVALID_STATE);
    assert(app_motor_control_core_apply(&c,APP_MOTOR_CONTROL_ACTION_BENCH_PREPARE)==APP_MOTOR_CONTROL_OK);
    tick(&c,1199); assert(f.output[0]==200 && c.bench.remaining_ms==1);
    tick(&c,1200); assert(!f.output[0] && c.bench.enabled && c.bench.completed_pulses==1);
    /* Immediate reverse respects 50ms of zero after the last energized tick. */
    assert(app_motor_control_core_pulse(&c,-300,1200,1200)==APP_MOTOR_CONTROL_OK);
    tick(&c,1200); assert(!f.output[0] && !f.output[1]);
    tick(&c,1249); assert(!f.output[1]);
    tick(&c,1250); assert(f.output[1]==300);
    tick(&c,1400); assert(!f.output[1] && c.bench.completed_pulses==2);
    tick(&c,5000); assert(c.bench.enabled && !c.bench.pulse_active);
    assert(app_motor_control_core_pulse(&c,300,5000,5000)==APP_MOTOR_CONTROL_OK);
    tick(&c,5000); assert(f.output[0]==300);
    tick(&c,5250); assert(!c.bench.enabled && !f.output[0] && !c.snapshot.armed);
    app_motor_control_core_deinit(&c);
    puts("motor bench: fixed deadline, repeated tap rejection, reverse gap, timeout and idle ready passed");
}
static void test_stop_paths(void)
{
    for (unsigned kind=0;kind<3;++kind) {
        fixture_t f={0}; app_motor_control_core_t c; core_init(&c,&f,10);
        assert(app_motor_control_core_apply(&c,APP_MOTOR_CONTROL_ACTION_BENCH_PREPARE)==APP_MOTOR_CONTROL_OK);
        assert(app_motor_control_core_pulse(&c,100,10,10)==APP_MOTOR_CONTROL_OK);
        tick(&c,10); assert(f.output[0]==100);
        if (kind==2) { app_motor_control_core_deinit(&c); assert(!f.output[0]); continue; }
        const app_motor_control_action_t action=kind==0 ? APP_MOTOR_CONTROL_ACTION_DISARM : APP_MOTOR_CONTROL_ACTION_ESTOP;
        assert(app_motor_control_core_apply(&c,action)==APP_MOTOR_CONTROL_OK);
        tick(&c,20); assert(!c.bench.enabled && !f.output[0]);
        assert(app_motor_control_core_pulse(&c,100,20,20)==APP_MOTOR_CONTROL_INVALID_STATE);
        if (kind==1) {
            assert(app_motor_control_core_apply(&c,APP_MOTOR_CONTROL_ACTION_BENCH_PREPARE)==APP_MOTOR_CONTROL_INVALID_STATE);
            assert(app_motor_control_core_apply(&c,APP_MOTOR_CONTROL_ACTION_CLEAR_ESTOP)==APP_MOTOR_CONTROL_OK);
            tick(&c,30); assert(!c.bench.enabled && !c.snapshot.armed);
        }
        app_motor_control_core_deinit(&c);
    }
    puts("motor bench: stop, latched E-STOP, explicit reset and teardown passed");
}
static void test_fault_and_stale_control(void)
{
    fixture_t f={0}; app_motor_control_core_t c; core_init(&c,&f,0);
    f.fail_open=true;
    assert(app_motor_control_core_apply(&c,APP_MOTOR_CONTROL_ACTION_BENCH_PREPARE)==APP_MOTOR_CONTROL_INVALID_STATE);
    assert(c.bench.fault && !c.bench.enabled); f.fail_open=false;
    assert(app_motor_control_core_apply(&c,APP_MOTOR_CONTROL_ACTION_BENCH_PREPARE)==APP_MOTOR_CONTROL_INVALID_STATE);
    app_motor_control_core_deinit(&c);
    memset(&f,0,sizeof(f)); core_init(&c,&f,0);
    assert(app_motor_control_core_apply(&c,APP_MOTOR_CONTROL_ACTION_BENCH_PREPARE)==APP_MOTOR_CONTROL_OK);
    assert(app_motor_control_core_pulse(&c,100,0,200)==APP_MOTOR_CONTROL_INVALID_STATE);
    const app_motor_safety_command_t unsafe={.axis={1000,1000,1000}};
    assert(app_motor_control_core_submit(&c,&unsafe,200)==APP_MOTOR_CONTROL_INVALID_STATE);
    assert(app_motor_control_core_pulse(&c,301,200,200)==APP_MOTOR_CONTROL_INVALID_ARGUMENT);
    f.fail_write=f.writes+2;
    assert(app_motor_control_core_pulse(&c,300,200,200)==APP_MOTOR_CONTROL_OK);
    assert(app_motor_control_core_tick(&c,200)==APP_MOTOR_CONTROL_INVALID_STATE);
    assert(c.bench.fault && !c.bench.enabled && !c.snapshot.armed && !f.output[0]);
    app_motor_control_core_deinit(&c);
    puts("motor bench: initialization/write fault latch, stale pulse and generic command isolation passed");
}
static void test_wrap_and_inbox(void)
{
    fixture_t f={0}; app_motor_control_core_t c; const uint32_t start=UINT32_MAX-99;
    core_init(&c,&f,start);
    assert(app_motor_control_core_apply(&c,APP_MOTOR_CONTROL_ACTION_BENCH_PREPARE)==APP_MOTOR_CONTROL_OK);
    assert(app_motor_control_core_pulse(&c,100,start,start)==APP_MOTOR_CONTROL_OK);
    tick(&c,start); tick(&c,99); assert(f.output[0]==100);
    tick(&c,100); assert(!f.output[0] && c.bench.completed_pulses==1);
    app_motor_control_core_deinit(&c);
    app_motor_control_inbox_t inbox; app_motor_control_inbox_init(&inbox);
    assert(app_motor_control_inbox_post(&inbox,APP_MOTOR_CONTROL_ACTION_BENCH_PREPARE)==APP_MOTOR_CONTROL_OK);
    assert(app_motor_control_inbox_pulse(&inbox,200,10)==APP_MOTOR_CONTROL_OK);
    assert(app_motor_control_inbox_post(&inbox,APP_MOTOR_CONTROL_ACTION_DISARM)==APP_MOTOR_CONTROL_OK);
    assert(inbox.count==0);
    assert(app_motor_control_inbox_pulse(&inbox,100,20)==APP_MOTOR_CONTROL_INVALID_STATE);
    assert(app_motor_control_inbox_post(&inbox,APP_MOTOR_CONTROL_ACTION_BENCH_PREPARE)==APP_MOTOR_CONTROL_INVALID_STATE);
    puts("motor bench: clock wrap and priority stop flush/block passed");
}
static void assert_fixture_zero(const fixture_t *f)
{
    for (unsigned i = 0; i < APP_MOTOR_DRV8833_INPUT_COUNT; ++i) assert(!f->output[i]);
}

static void test_three_axis_selection(void)
{
    for (uint8_t axis = 0; axis < APP_MOTOR_SAFETY_AXIS_COUNT; ++axis) {
        fixture_t f = {0}; app_motor_control_core_t c; core_init(&c, &f, 1000);
        const app_motor_control_action_t select =
            (app_motor_control_action_t)(APP_MOTOR_CONTROL_ACTION_BENCH_M1 + axis);
        assert(app_motor_control_core_apply(&c, select) == APP_MOTOR_CONTROL_OK);
        assert(c.bench.selected_axis == axis && !c.bench.enabled && !f.opens);
        assert_fixture_zero(&f);
        assert(app_motor_control_core_apply(&c, APP_MOTOR_CONTROL_ACTION_BENCH_PREPARE) == APP_MOTOR_CONTROL_OK);
        assert(app_motor_control_core_tick(&c, 1000) == APP_MOTOR_CONTROL_OK);
        assert(app_motor_control_core_pulse_axis(&c, axis, 200, 1000, 1000) == APP_MOTOR_CONTROL_OK);
        assert(app_motor_control_core_tick(&c, 1000) == APP_MOTOR_CONTROL_OK);
        assert(f.output[axis * 2U] == 200);
        for (unsigned i = 0; i < APP_MOTOR_DRV8833_INPUT_COUNT; ++i)
            if (i != axis * 2U) assert(!f.output[i]);
        assert(app_motor_control_core_tick(&c, 1200) == APP_MOTOR_CONTROL_OK);
        assert_fixture_zero(&f);
        assert(app_motor_control_core_pulse_axis(&c, axis, -300, 1200, 1200) == APP_MOTOR_CONTROL_OK);
        assert(app_motor_control_core_tick(&c, 1250) == APP_MOTOR_CONTROL_OK);
        assert(f.output[axis * 2U + 1U] == 300);
        /* Selection interrupts an active pulse and invalidates old-axis requests. */
        const uint8_t next = (uint8_t)((axis + 1U) % APP_MOTOR_SAFETY_AXIS_COUNT);
        assert(app_motor_control_core_apply(&c,
            (app_motor_control_action_t)(APP_MOTOR_CONTROL_ACTION_BENCH_M1 + next)) == APP_MOTOR_CONTROL_OK);
        assert(!c.bench.enabled && !c.bench.pulse_active && c.bench.selected_axis == next);
        assert_fixture_zero(&f);
        assert(app_motor_control_core_apply(&c, APP_MOTOR_CONTROL_ACTION_BENCH_PREPARE) == APP_MOTOR_CONTROL_OK);
        assert(app_motor_control_core_pulse_axis(&c, axis, 100, 1300, 1300) == APP_MOTOR_CONTROL_INVALID_STATE);
        assert(app_motor_control_core_tick(&c, 1300) == APP_MOTOR_CONTROL_OK);
        assert_fixture_zero(&f);
        assert(app_motor_control_core_pulse_axis(&c, next, 100, 1400, 1400) == APP_MOTOR_CONTROL_OK);
        assert(app_motor_control_core_tick(&c, 1400) == APP_MOTOR_CONTROL_OK);
        assert(f.output[next * 2U] == 100);
        assert(app_motor_control_core_apply(&c, APP_MOTOR_CONTROL_ACTION_ESTOP) == APP_MOTOR_CONTROL_OK);
        assert_fixture_zero(&f);
        assert(app_motor_control_core_apply(&c, select) == APP_MOTOR_CONTROL_OK);
        assert(app_motor_control_core_apply(&c, APP_MOTOR_CONTROL_ACTION_BENCH_PREPARE) == APP_MOTOR_CONTROL_INVALID_STATE);
        app_motor_control_core_deinit(&c);
    }
    puts("three-axis bench: isolation, forward/reverse deadlines, switch-stop, stale-axis rejection and E-STOP passed");
}

static void test_three_axis_write_faults(void)
{
    for (unsigned failed_input = 1; failed_input <= APP_MOTOR_DRV8833_INPUT_COUNT; ++failed_input) {
        fixture_t f = {0}; app_motor_drv8833_handle_t d = driver(&f);
        assert(app_motor_drv8833_start(d) == APP_MOTOR_DRV8833_OK);
        app_motor_output_gate_plan_t p = {.outputs_allowed = true};
        p.motor[2].input_b_permille = 200;
        f.fail_write = failed_input;
        assert(app_motor_drv8833_apply(d, &p) == APP_MOTOR_DRV8833_IO_ERROR);
        assert_fixture_zero(&f);
        assert(app_motor_drv8833_start(d) == APP_MOTOR_DRV8833_INVALID_STATE);
        app_motor_drv8833_destroy(&d);
    }
    fixture_t f = {0}; app_motor_drv8833_handle_t d = driver(&f);
    assert(app_motor_drv8833_start(d) == APP_MOTOR_DRV8833_OK);
    for (unsigned axis = 0; axis < APP_MOTOR_SAFETY_AXIS_COUNT; ++axis) {
        app_motor_output_gate_plan_t p = {.outputs_allowed = true};
        p.motor[axis].input_a_permille = 100;
        assert(app_motor_drv8833_apply(d, &p) == APP_MOTOR_DRV8833_OK);
        assert(f.output[axis * 2U] == 100);
        for (unsigned other = 0; other < APP_MOTOR_SAFETY_AXIS_COUNT; ++other)
            if (other != axis) assert(!f.output[other * 2U] && !f.output[other * 2U + 1U]);
    }
    app_motor_drv8833_destroy(&d);
    assert_fixture_zero(&f);
    puts("three-axis bench: every write failure zeros six inputs; cross-axis break-before-make passed");
}

static void test_selection_priority(void)
{
    app_motor_control_inbox_t q; app_motor_control_inbox_init(&q);
    assert(app_motor_control_inbox_pulse_axis(&q, 0, 200, 1) == APP_MOTOR_CONTROL_OK);
    assert(app_motor_control_inbox_post(&q, APP_MOTOR_CONTROL_ACTION_BENCH_M2) == APP_MOTOR_CONTROL_OK);
    assert(q.count == 0 && q.priority_pending);
    assert(app_motor_control_inbox_pulse_axis(&q, 1, 200, 2) == APP_MOTOR_CONTROL_INVALID_STATE);
    assert(app_motor_control_inbox_post(&q, APP_MOTOR_CONTROL_ACTION_BENCH_PREPARE) == APP_MOTOR_CONTROL_INVALID_STATE);
    assert(app_motor_control_inbox_post(&q, APP_MOTOR_CONTROL_ACTION_BENCH_M3) == APP_MOTOR_CONTROL_OK);
    assert(q.priority_action == APP_MOTOR_CONTROL_ACTION_BENCH_M3);
    assert(app_motor_control_inbox_post(&q, APP_MOTOR_CONTROL_ACTION_ESTOP) == APP_MOTOR_CONTROL_OK);
    assert(app_motor_control_inbox_post(&q, APP_MOTOR_CONTROL_ACTION_BENCH_M1) == APP_MOTOR_CONTROL_INVALID_STATE);
    assert(q.priority_action == APP_MOTOR_CONTROL_ACTION_ESTOP);
    assert(app_motor_control_inbox_pulse_axis(&q, 4, 100, 3) == APP_MOTOR_CONTROL_INVALID_ARGUMENT);
    puts("three-axis bench: selection flush, latest choice, prepare/pulse inhibition and E-STOP priority passed");
}

static void test_all_motors(void)
{
    for (unsigned scenario = 0; scenario < 4; ++scenario) {
        fixture_t f = {0}; app_motor_control_core_t c; core_init(&c, &f, 1000);
        assert(app_motor_control_core_apply(&c, APP_MOTOR_CONTROL_ACTION_BENCH_ALL) == APP_MOTOR_CONTROL_OK);
        assert(c.bench.selected_axis == APP_MOTOR_CONTROL_BENCH_ALL && !c.bench.enabled);
        assert(app_motor_control_core_apply(&c, APP_MOTOR_CONTROL_ACTION_BENCH_PREPARE) == APP_MOTOR_CONTROL_OK);
        assert(app_motor_control_core_pulse_axis(&c, APP_MOTOR_CONTROL_BENCH_ALL, 200, 1000, 1000) == APP_MOTOR_CONTROL_OK);
        assert(app_motor_control_core_tick(&c, 1000) == APP_MOTOR_CONTROL_OK);
        for (unsigned i = 0; i < APP_MOTOR_SAFETY_AXIS_COUNT; ++i) {
            assert(f.output[i * 2U] == 200 && !f.output[i * 2U + 1U]);
            assert(c.bench.applied_motor[i].input_a_permille == 200);
        }
        if (scenario == 0) {
            assert(app_motor_control_core_tick(&c, 1199) == APP_MOTOR_CONTROL_OK);
            assert(f.output[0] == 200 && f.output[2] == 200 && f.output[4] == 200);
            assert(app_motor_control_core_tick(&c, 1200) == APP_MOTOR_CONTROL_OK);
            assert_fixture_zero(&f);
            assert(c.bench.completed_pulses == 1 && c.bench.enabled);
            assert(app_motor_control_core_pulse_axis(&c, APP_MOTOR_CONTROL_BENCH_ALL, -300, 1200, 1200) == APP_MOTOR_CONTROL_OK);
            assert(app_motor_control_core_tick(&c, 1200) == APP_MOTOR_CONTROL_OK);
            assert_fixture_zero(&f);
            assert(app_motor_control_core_tick(&c, 1250) == APP_MOTOR_CONTROL_OK);
            assert(f.output[1] == 300 && f.output[3] == 300 && f.output[5] == 300);
            assert(app_motor_control_core_tick(&c, 1400) == APP_MOTOR_CONTROL_OK);
        } else if (scenario == 1) {
            assert(app_motor_control_core_apply(&c, APP_MOTOR_CONTROL_ACTION_BENCH_M2) == APP_MOTOR_CONTROL_OK);
            assert(!c.bench.enabled && !c.bench.pulse_active);
            assert(app_motor_control_core_pulse_axis(&c, APP_MOTOR_CONTROL_BENCH_ALL, 100, 1010, 1010) == APP_MOTOR_CONTROL_INVALID_STATE);
        } else if (scenario == 2) {
            assert(app_motor_control_core_apply(&c, APP_MOTOR_CONTROL_ACTION_ESTOP) == APP_MOTOR_CONTROL_OK);
            assert(app_motor_control_core_apply(&c, APP_MOTOR_CONTROL_ACTION_BENCH_PREPARE) == APP_MOTOR_CONTROL_INVALID_STATE);
        } else {
            f.fail_write = f.writes + 6U;
            assert(app_motor_control_core_tick(&c, 1010) == APP_MOTOR_CONTROL_INVALID_STATE);
            assert(c.bench.fault && !c.bench.enabled);
        }
        assert_fixture_zero(&f);
        for (unsigned i = 0; i < APP_MOTOR_SAFETY_AXIS_COUNT; ++i)
            assert(!c.bench.applied_motor[i].input_a_permille && !c.bench.applied_motor[i].input_b_permille);
        app_motor_control_core_deinit(&c);
    }
    puts("all-motor bench: simultaneous forward/reverse, deadline, switch, E-STOP and fault stop passed");
}

static void test_power_range(void)
{
    for (int duty=100; duty<=1000; duty+=100) {
        for (int sign=-1; sign<=1; sign+=2) {
            fixture_t f={0}; app_motor_control_core_t c;
            core_init(&c,&f,1000);
            assert(app_motor_control_core_apply(&c,APP_MOTOR_CONTROL_ACTION_BENCH_ALL)==APP_MOTOR_CONTROL_OK);
            assert(app_motor_control_core_apply(&c,APP_MOTOR_CONTROL_ACTION_BENCH_PREPARE)==APP_MOTOR_CONTROL_OK);
            app_motor_control_inbox_t inbox; app_motor_control_inbox_init(&inbox);
            assert(app_motor_control_inbox_pulse_axis(&inbox,APP_MOTOR_CONTROL_BENCH_ALL,(int16_t)(sign*duty),1000)==APP_MOTOR_CONTROL_OK);
            app_motor_control_request_t r; bool priority;
            assert(app_motor_control_inbox_take_next(&inbox,&r,&priority) && !priority);
            assert(app_motor_control_core_pulse_axis(&c,r.axis,r.pulse_permille,r.received_ms,1000)==APP_MOTOR_CONTROL_OK);
            assert(app_motor_control_core_tick(&c,1000)==APP_MOTOR_CONTROL_OK);
            for (unsigned i=0;i<3;++i) assert(f.output[i*2+(sign<0)]==duty);
            assert(app_motor_control_core_tick(&c,1199)==APP_MOTOR_CONTROL_OK);
            assert(app_motor_control_core_tick(&c,1200)==APP_MOTOR_CONTROL_OK);
            assert_fixture_zero(&f); assert(c.bench.completed_pulses==1);
            app_motor_control_core_deinit(&c);
        }
    }
    app_motor_control_inbox_t inbox; app_motor_control_inbox_init(&inbox);
    const int16_t bad[]={0,99,301,1001,-1001,INT16_MIN,INT16_MAX};
    for (unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);++i)
        assert(app_motor_control_inbox_pulse(&inbox,bad[i],0)==APP_MOTOR_CONTROL_INVALID_ARGUMENT);
    puts("bench: all ten power levels in both directions, three outputs, 200ms deadline and invalid bounds passed");
}

int main(void)
{
    test_driver(); test_faults(); test_pulse_timing(); test_stop_paths();
    test_fault_and_stale_control(); test_wrap_and_inbox();
    test_three_axis_selection(); test_three_axis_write_faults(); test_selection_priority();
    test_all_motors(); test_power_range();
    puts("app_motor_drv8833: 11 fault/timing test groups passed (injected HAL)");
    return 0;
}
