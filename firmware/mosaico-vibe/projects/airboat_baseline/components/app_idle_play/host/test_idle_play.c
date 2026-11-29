// SPDX-License-Identifier: Apache-2.0
#include "app_idle_play.h"
#include "app_body_response.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <math.h>

static app_idle_play_t idle;
static app_response_t response;
static app_response_context_t context;
static app_response_snapshot_t view;
static app_response_event_t event;
static app_body_response_t body;
static app_body_response_snapshot_t candidate;
static app_flight_snapshot_t flight;
static app_body_response_config_t config;

static void scheduling(void)
{
    for (uint32_t seed = 0; seed < 50; ++seed) {
        app_idle_play_init(&idle, seed);
        uint32_t now = UINT32_MAX - 25000U;
        unsigned seen = 0U;
        app_idle_play_choice_t previous = APP_IDLE_PLAY_NONE;
        for (unsigned i = 0; i < 100; ++i) {
            assert(app_idle_play_tick(&idle, true, true, now) == APP_IDLE_PLAY_NONE);
            assert(idle.wait_ms >= APP_IDLE_PLAY_MIN_WAIT_MS && idle.wait_ms <= APP_IDLE_PLAY_MAX_WAIT_MS);
            now += idle.wait_ms - 1U;
            assert(app_idle_play_tick(&idle, true, true, now) == APP_IDLE_PLAY_NONE);
            ++now;
            const app_idle_play_choice_t choice = app_idle_play_tick(&idle, true, true, now);
            assert(choice >= APP_IDLE_PLAY_LOOK_LEFT && choice <= APP_IDLE_PLAY_FACE_WINK && choice != previous);
            assert(app_idle_play_emote(choice));
            seen |= 1U << choice;
            previous = choice;
            now += 2400U;
        }
        assert(seen == 62U && idle.count == 100U);
    }
    puts("PASS 5000 choices: wait boundaries, all variations, no repeat, clock wrap");
}

static void interruptions(void)
{
    app_idle_play_init(&idle, 23U);
    assert(!app_idle_play_tick(&idle, true, true, 100U));
    const uint32_t old_deadline = 100U + idle.wait_ms;
    assert(!app_idle_play_tick(&idle, false, true, old_deadline - 1U));
    assert(!app_idle_play_tick(&idle, true, true, old_deadline));
    assert(!app_idle_play_tick(&idle, true, true, old_deadline + APP_IDLE_PLAY_MIN_WAIT_MS - 1U));
    assert(!app_idle_play_tick(&idle, true, false, old_deadline + 50000U));
    assert(!app_idle_play_tick(&idle, true, true, old_deadline + 50001U));
    app_idle_play_interrupt(&idle);
    assert(!app_idle_play_tick(&idle, true, true, 100000U));
    assert(!app_idle_play_tick(&idle, true, true, 99999U));
    assert(!idle.waiting);
    assert(!app_idle_play_tick(&idle, true, true, 200000U));
    assert(app_idle_play_tick(&idle, true, true, 500000U));
    assert(!app_idle_play_tick(&idle, true, true, 500000U));
    assert(idle.count == 1U);
    puts("PASS interruption restarts full wait; no deadline backlog or backwards-clock replay");
}

static void reset_body(void)
{
    assert(app_response_init(&response));
    app_body_response_default_config(&config);
    assert(app_body_response_init(&body, &config));
    context = (app_response_context_t){.home = true,
        .companion = {.mode = APP_COMPANION_MODE_TETHERED, .motion_allowed = true,
            .expression = APP_COMPANION_EXPRESSION_DOCKED, .action_epoch = 3U}};
    flight = (app_flight_snapshot_t){.valid = true, .heading_valid = true,
        .state = APP_FLIGHT_READY, .epoch = 2U};
}

static void body_tick(uint32_t now)
{
    flight.timestamp_us = (uint64_t)now * 1000U;
    assert(app_response_update(&response, &context, NULL, now, &view));
    assert(app_body_response_update(&body, &response, &view, &context.companion,
        &flight, (uint64_t)now * 1000U, &candidate));
}

static void motion_recipes(void)
{
    for (unsigned choice = APP_IDLE_PLAY_LOOK_LEFT; choice <= APP_IDLE_PLAY_SWAY; ++choice) {
        reset_body();
        event = (app_response_event_t){.kind = APP_RESPONSE_EVENT_IDLE_LOOK,
            .sequence = 1U, .action_epoch = 3U};
        strcpy(event.emote, app_idle_play_emote((app_idle_play_choice_t)choice));
        assert(app_response_update(&response, &context, &event, 0U, &view));
        assert(view.event_result == APP_RESPONSE_ACCEPTED && view.duration_ms >= 8300U);
        const uint32_t duration = view.duration_ms;
        bool moved = false;
        bool lift_positive=false,lift_negative=false,thrust_positive=false,thrust_negative=false;
        unsigned coasts = 0;
        for (uint32_t now = 0U; now < duration; now += 50U) {
            body_tick(now);
            assert(candidate.target_valid);
            if (now == 1300U && choice != APP_IDLE_PLAY_SWAY)
                assert(choice == APP_IDLE_PLAY_LOOK_LEFT ? candidate.offset_deg == -15 : candidate.offset_deg == 15);
            if (!view.expression.motion_axis[0] && !view.expression.motion_axis[1] &&
                !view.expression.motion_axis[2]) {
                assert(candidate.target.limit_permille == 0);
                ++coasts;
            }
            if (candidate.offset_deg != 0) moved = true;
            lift_positive |= candidate.lift_permille>0;
            lift_negative |= candidate.lift_permille<0;
            thrust_positive |= candidate.thrust_permille>0;
            thrust_negative |= candidate.thrust_permille<0;
            assert(candidate.lift_permille>=-350 && candidate.lift_permille<=350);
            assert(candidate.thrust_permille>=-350 && candidate.thrust_permille<=350);
        }
        assert(moved && lift_positive && lift_negative && thrust_positive && thrust_negative && coasts >= 48);
        app_response_cancel_idle(&response);
        body_tick(duration);
        assert(!candidate.target_valid && view.recipe == APP_RESPONSE_QUIET);
        assert(!candidate.lift_permille && !candidate.thrust_permille);
        body_tick(50000U);
        assert(!candidate.target_valid);
        context.voice = APP_RESPONSE_VOICE_LISTENING;
        body_tick(50050U);
        assert(view.recipe == APP_RESPONSE_LISTENING); /* Cancel did not block voice. */
    }
    reset_body();
    context.companion.expression = APP_COMPANION_EXPRESSION_WALKING;
    body_tick(0U);
    assert(view.recipe == APP_RESPONSE_ACKNOWLEDGE);
    body_tick(1700U);
    assert(view.recipe == APP_RESPONSE_QUIET);
    puts("PASS three-axis idle recipes, mirrored yaw, bounded signed translation, cancellation, finite preparation");
    for (unsigned choice=APP_IDLE_PLAY_FACE_RELAXED; choice<=APP_IDLE_PLAY_FACE_WINK; ++choice) {
        reset_body();
        event=(app_response_event_t){.kind=APP_RESPONSE_EVENT_IDLE_LOOK,.sequence=1,.action_epoch=3};
        strcpy(event.emote,app_idle_play_emote((app_idle_play_choice_t)choice));
        assert(app_response_update(&response,&context,&event,0,&view));
        const uint32_t duration=view.duration_ms;
        assert(duration<=3200 && duration>=2600);
        for (uint32_t now=0; now<=duration; now+=50) {
            body_tick(now);
            assert(!candidate.target_valid && !candidate.lift_permille && !candidate.thrust_permille);
        }
        assert(view.recipe==APP_RESPONSE_QUIET);
    }
    puts("PASS relaxed/wink idle choices have finite faces and no motor candidates");
}

static bool stable_at(uint64_t now_us)
{
    flight.timestamp_us = now_us;
    return app_idle_play_settled(&idle, true, true, &flight, now_us);
}

static void settling(void)
{
    app_idle_play_init(&idle, 4);
    flight = (app_flight_snapshot_t){.valid=true, .heading_valid=true,
        .state=APP_FLIGHT_READY, .epoch=1};
    uint64_t now = 1000000;
    assert(!stable_at(now));
    for (unsigned i=1; i<30; ++i) assert(!stable_at(now+i*50000));
    now += APP_IDLE_PLAY_SETTLE_US;
    assert(stable_at(now));
    assert(!app_idle_play_tick(&idle, true, true, (uint32_t)(now/1000)) && idle.waiting);
    /* A single bad sample discards the entire pending 60-120 s wait. */
    for (unsigned fault=0; fault<9; ++fault) {
        flight.gyro_body_dps[0]=fault==0 ? 5.1f : 0;
        flight.gyro_body_dps[1]=fault==1 ? -5.1f : 0;
        flight.gyro_body_dps[2]=fault==2 ? NAN : 0;
        flight.roll_deg=fault==3 ? 15.1f : 0;
        flight.pitch_deg=fault==4 ? -15.1f : 0;
        flight.yaw_rate_dps=fault==5 ? 5.1f : 0;
        flight.valid=fault!=6;
        flight.timestamp_us=now+(fault==7 ? 1 : 0);
        if (fault==8) flight.timestamp_us=now-100000;
        assert(!app_idle_play_settled(&idle,true,true,&flight,now));
        assert(!idle.waiting && !idle.settling);
    }
    flight.valid=true; flight.timestamp_us=now;
    assert(!stable_at(now));
    for (unsigned i=1; i<=30; ++i) (void)stable_at(now+i*50000);
    now+=APP_IDLE_PLAY_SETTLE_US;
    assert(stable_at(now));
    ++flight.epoch;
    assert(!stable_at(now)); /* A new fusion epoch must settle again. */
    now+=200000;
    assert(!stable_at(now)); /* Fresh endpoint cannot bridge a long unseen gap. */
    assert(!stable_at(now-1)); /* Backwards time cannot complete settling. */
    assert(!app_idle_play_settled(&idle,true,false,&flight,now));
    assert(!idle.settling); /* Own play resets the next gate, never cancels a clip. */
    assert(app_idle_play_settled(&idle,false,true,NULL,now));
    puts("PASS continuous attitude settling, rate/tilt/stale rejection, epoch/gap/clock reset, BERTH bypass");
}

static void preemption(void)
{
    for (unsigned interrupt = 0; interrupt < 5U; ++interrupt) {
        reset_body();
        event = (app_response_event_t){.kind = APP_RESPONSE_EVENT_IDLE_LOOK,
            .sequence = 1U, .action_epoch = 3U};
        strcpy(event.emote, "beat_swing");
        assert(app_response_update(&response, &context, &event, 0U, &view));
        body_tick(0U);
        body_tick(50U);
        switch (interrupt) {
        case 0: context.voice = APP_RESPONSE_VOICE_LISTENING; break;
        case 1: context.user_control = true; break;
        case 2: context.home = false; break;
        case 3: context.companion.estop_latched = true; break;
        default: context.companion.sensor_stale = true; break;
        }
        body_tick(100U);
        assert(!candidate.target_valid);
        assert(!candidate.lift_permille && !candidate.thrust_permille);
        context.voice = APP_RESPONSE_VOICE_NONE;
        context.user_control = false;
        context.home = true;
        context.companion.estop_latched = context.companion.sensor_stale = false;
        body_tick(150U);
        assert(view.recipe == APP_RESPONSE_QUIET && !candidate.target_valid);
    }
    reset_body();
    context.companion.mode = APP_COMPANION_MODE_BERTH;
    context.companion.motion_allowed = false;
    event = (app_response_event_t){.kind = APP_RESPONSE_EVENT_IDLE_LOOK,
        .sequence = 1U, .action_epoch = 3U};
    strcpy(event.emote, "look_left");
    assert(app_response_update(&response, &context, &event, 0U, &view));
    body_tick(0U);
    body_tick(650U);
    assert(view.recipe == APP_RESPONSE_IDLE_LOOK && !candidate.target_valid);
    puts("PASS voice, takeover, page exit, estop, stale sensors withdraw; BERTH is expression only");
}

int main(void)
{
    scheduling(); interruptions(); motion_recipes(); preemption(); settling();
    puts("app_idle_play: 5 scenario groups passed");
    return 0;
}
