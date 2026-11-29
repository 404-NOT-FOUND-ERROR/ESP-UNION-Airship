// SPDX-License-Identifier: Apache-2.0
#include "app_response_triggers.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

static app_response_triggers_t owner;
static app_response_posture_t sample;
static app_response_event_kind_t event;
static uint64_t clock_ms;

static void reset(uint64_t start)
{
    clock_ms = start;
    app_response_triggers_init(&owner, (uint32_t)clock_ms);
    sample = (app_response_posture_t){.valid = true};
}

static bool frame(float angle, bool available, bool quiet)
{
    const float r = angle * 0.01745329252f;
    sample.timestamp_us = clock_ms * 1000U;
    sample.accel_g[0] = sinf(r);
    sample.accel_g[2] = -cosf(r);
    const bool raised = app_response_triggers_update(&owner, &sample,
        available, quiet, (uint32_t)clock_ms, &event);
    clock_ms += 50U;
    return raised;
}

static void hold(float angle, uint32_t ms, bool available, bool quiet, bool expect_none)
{
    for (uint32_t t = 0; t < ms; t += 50U) {
        const bool raised = frame(angle, available, quiet);
        if (expect_none) assert(!raised);
    }
}

static void baseline(float angle)
{
    hold(angle, 850U, true, true, true);
    assert(owner.baseline_ready && owner.armed);
}

static void test_threshold_hold_return(void)
{
    reset(1000U); baseline(0.0f);
    hold(21.0f, 1000U, true, true, true);
    hold(25.0f, 200U, true, true, true);
    assert(frame(25.0f, true, true) && event == APP_RESPONSE_EVENT_TILT);
    hold(25.0f, 5000U, true, true, true);
    hold(11.0f, 500U, true, true, true); assert(!owner.armed);
    hold(0.0f, 350U, true, true, true); assert(owner.armed);
    hold(-25.0f, 200U, true, true, true);
    assert(frame(-25.0f, true, true)); assert(owner.tilt_count == 2U);
    puts("PASS tilt threshold, sample hold, one-shot and return hysteresis");
}

static void test_any_initial_orientation(void)
{
    for (int axis = 0; axis < 3; ++axis) {
        reset(1000U);
        for (unsigned t = 0; t < 18U; ++t) {
            sample = (app_response_posture_t){.valid=true,.timestamp_us=clock_ms*1000U};
            sample.accel_g[axis] = 1.0f;
            assert(!app_response_triggers_update(&owner,&sample,true,true,(uint32_t)clock_ms,&event));
            clock_ms += 50U;
        }
        assert(owner.baseline_ready);
    }
    reset(1000U); baseline(90.0f);
    hold(115.0f, 200U, true, true, true); assert(frame(115.0f,true,true));
    puts("PASS flat, upright and side baselines without absolute Euler assumptions");
}

static void test_duplicate_stale_and_clock(void)
{
    reset(1000U); baseline(0.0f);
    assert(!frame(25.0f,true,true));
    const uint64_t stamp = sample.timestamp_us;
    for (unsigned i=0; i<10U; ++i) {
        assert(!app_response_triggers_update(&owner,&sample,true,true,
            (uint32_t)(stamp/1000U+50U),&event));
    }
    assert(!app_response_triggers_update(&owner,&sample,true,true,
        (uint32_t)(stamp/1000U+101U),&event));
    assert(!owner.baseline_ready);
    reset(1000U); baseline(0.0f);
    sample.timestamp_us = (clock_ms+100U)*1000U;
    assert(!app_response_triggers_update(&owner,&sample,true,true,(uint32_t)clock_ms,&event));
    assert(!owner.baseline_ready);
    reset(1000U); baseline(0.0f); clock_ms += APP_RESPONSE_HOLD_MAX_GAP_MS;
    assert(!frame(25.0f,true,true) && owner.baseline_ready);
    hold(25.0f,150U,true,true,true); assert(frame(25.0f,true,true));
    puts("PASS duplicates, stale/future samples; delayed consumer reconfirms hold");
}

static void test_invalid_and_dynamic(void)
{
    reset(1000U); baseline(0.0f);
    sample.valid=false; assert(!frame(25.0f,true,true) && !owner.baseline_ready);
    sample.valid=true; baseline(0.0f);
    sample.gyro_dps[0]=80.0f; hold(25.0f,500U,true,true,true);
    sample.gyro_dps[0]=0.0f;
    hold(25.0f,200U,true,true,true); assert(frame(25.0f,true,true));
    reset(1000U); baseline(0.0f);
    sample.accel_g[1]=2.0f; hold(25.0f,500U,true,true,true);
    sample.accel_g[1]=0.0f; hold(25.0f,200U,true,true,true); assert(frame(25.0f,true,true));
    sample.accel_g[1]=NAN; hold(25.0f,500U,true,true,true);
    sample.accel_g[1]=0.0f; sample.gyro_dps[2]=INFINITY;
    hold(25.0f,500U,true,true,true);
    puts("PASS faulted sample, fast rotation, dynamic acceleration and nonfinite values");
}

static void test_baseline_requires_steady_samples(void)
{
    reset(1000U);
    for (unsigned i=0; i<30U; ++i) assert(!frame((i&1U)?10.0f:0.0f,true,true));
    assert(!owner.baseline_ready); baseline(0.0f);
    puts("PASS baseline does not settle while being moved");
}

static void test_busy_rebases_and_no_replay(void)
{
    reset(1000U); baseline(0.0f);
    hold(25.0f,1000U,false,false,true); assert(!owner.baseline_ready);
    baseline(25.0f); assert(owner.tilt_count==0U);
    hold(0.0f,200U,true,true,true); assert(frame(0.0f,true,true));
    puts("PASS dialogue, preview, navigation and user event exclusion rebase current pose");
}

static void test_idle_and_interaction(void)
{
    reset(1000U);
    assert(!app_response_triggers_update(&owner,NULL,true,true,25999U,&event));
    assert(app_response_triggers_update(&owner,NULL,true,true,26000U,&event));
    assert(event==APP_RESPONSE_EVENT_IDLE_LOOK);
    assert(!app_response_triggers_update(&owner,NULL,true,false,27000U,&event));
    assert(!app_response_triggers_update(&owner,NULL,true,true,51999U,&event));
    assert(app_response_triggers_update(&owner,NULL,true,true,52000U,&event));
    app_response_triggers_interact(&owner,53000U);
    assert(!app_response_triggers_update(&owner,NULL,true,true,54000U,&event));
    assert(!app_response_triggers_update(&owner,NULL,false,false,70000U,&event));
    assert(!app_response_triggers_update(&owner,NULL,true,true,94999U,&event));
    assert(app_response_triggers_update(&owner,NULL,true,true,95000U,&event));
    puts("PASS 25 second idle timing, finite response pause and user/busy reset");
}

static void test_interaction_grace_and_wrap(void)
{
    reset(UINT64_C(0xffffffff)-450U);
    app_response_triggers_interact(&owner,(uint32_t)clock_ms);
    hold(0.0f,1500U,true,true,true); assert(!owner.baseline_ready);
    baseline(0.0f);
    hold(25.0f,200U,true,true,true); assert(frame(25.0f,true,true));
    const uint32_t start=(uint32_t)clock_ms;
    assert(!app_response_triggers_update(&owner,NULL,true,true,start+24949U,&event));
    assert(app_response_triggers_update(&owner,NULL,true,true,start+24950U,&event));
    puts("PASS touch grace, tilt and idle across 32-bit millisecond wrap");
}

static void test_arguments(void)
{
    app_response_triggers_init(NULL,0);
    app_response_triggers_interact(NULL,0);
    assert(!app_response_triggers_update(NULL,NULL,true,true,0,&event));
    assert(!app_response_triggers_update(&owner,NULL,true,true,0,NULL));
    puts("PASS invalid arguments");
}

int main(void)
{
    test_threshold_hold_return(); test_any_initial_orientation();
    test_duplicate_stale_and_clock(); test_invalid_and_dynamic();
    test_baseline_requires_steady_samples(); test_busy_rebases_and_no_replay();
    test_idle_and_interaction(); test_interaction_grace_and_wrap(); test_arguments();
    puts("PASS all 9 trigger groups");
    return 0;
}
