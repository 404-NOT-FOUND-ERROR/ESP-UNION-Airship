// SPDX-License-Identifier: Apache-2.0
#include "fixture.h"
#include <math.h>
#include <stdio.h>

#define CHECK(name) puts(name ": passed")
#define NEAR(a, b) assert(fabsf((a) - (b)) < 0.002f)

static void mapping(void)
{
    body_fixture_t *f = fixture_create();
    fixture_resolve(f, 1000000, APP_RESPONSE_EVENT_IDLE_LOOK, true);
    fixture_apply(f, 1000000);
    assert(f->output.target_valid);
    for (uint64_t t = 1050000; t <= 1600000; t += 50000)
        fixture_resolve(f, t, APP_RESPONSE_EVENT_COUNT, true);
    NEAR(f->output.offset_deg, 0);
    assert(f->selected.expression.face.gaze_x_permille == 700);
    fixture_resolve(f, 1950000, APP_RESPONSE_EVENT_COUNT, false);
    assert(!f->output.target_valid); /* Sparse data ends this response. */
    fixture_destroy(f);
    f = fixture_create();
    fixture_resolve(f, 1000000, APP_RESPONSE_EVENT_IDLE_LOOK, true);
    for (uint64_t now = 1050000; now <= 9300000; now += 50000) {
        fixture_resolve(f, now, APP_RESPONSE_EVENT_COUNT, true);
        fixture_apply(f, now);
        if (now == 2300000) NEAR(f->output.offset_deg, 15.0f);
        if (now == 5800000) NEAR(f->output.offset_deg, -15.0f);
        if (now >= 4200000 && now <= 5400000) {
            assert(f->output.target_valid && f->output.target.limit_permille == 0);
            assert(f->preview.yaw_permille == 0);
        }
        if (now == 9300000) assert(!f->output.target_valid && f->preview.yaw_permille == 0);
    }
    CHECK("look_eyes_lead_body_and_finish");
    fixture_destroy(f);

    f = fixture_create();
    fixture_resolve(f, 1000000, APP_RESPONSE_EVENT_TOUCH, true);
    for (uint64_t now = 1050000; now <= 2700000; now += 50000) {
        fixture_resolve(f, now, APP_RESPONSE_EVENT_COUNT, true);
        fixture_apply(f, now);
        if (now == 1250000) NEAR(f->output.offset_deg, 4.5f);
        if (now == 1600000) NEAR(f->output.offset_deg, -3.9f);
        if (now == 2700000) assert(!f->output.target_valid);
    }
    CHECK("happy_wag_and_f0_composition");
    fixture_destroy(f);
}

static void lease_and_cancel(void)
{
    body_fixture_t *f = fixture_create();
    fixture_resolve(f, 1000000, APP_RESPONSE_EVENT_TOUCH, true);
    fixture_apply(f, 1000000);
    const uint64_t sequence = f->output.target.sequence, expiry = f->output.target.expires_us;
    assert(app_body_response_update(&f->body, &f->response, &f->selected,
        &f->context.companion, &f->attitude, 1050000, &f->output));
    assert(f->output.target.sequence == sequence && f->output.target.expires_us == expiry);
    assert(app_flight_preview(f->flight, expiry, &f->preview));
    assert(f->preview.state == APP_FLIGHT_PREVIEW_EXPIRED && f->preview.yaw_permille == 0);
    CHECK("duplicate_read_never_renews_lease");
    assert(app_body_response_update(&f->body, &f->response, &f->selected,
        &f->context.companion, &f->attitude, expiry, &f->output));
    assert(!f->output.target_valid);
    fixture_resolve(f, expiry + 50000, APP_RESPONSE_EVENT_COUNT, true);
    assert(!f->output.target_valid);
    CHECK("expiry_cannot_resume_same_response");
    fixture_destroy(f);

    f = fixture_create();
    fixture_resolve(f, 1000000, APP_RESPONSE_EVENT_TOUCH, true);
    app_body_response_cancel(&f->body);
    fixture_resolve(f, 1050000, APP_RESPONSE_EVENT_COUNT, true);
    assert(f->output.state == APP_BODY_CANCELLED && !f->output.target_valid);
    fixture_resolve(f, 4100000, APP_RESPONSE_EVENT_TOUCH, true);
    /* A long IMU gap needs a subsequent anchor before a new response. */
    fixture_resolve(f, 4150000, APP_RESPONSE_EVENT_COUNT, true);
    assert(!f->output.target_valid);
    f->context.voice_generation++;
    fixture_resolve(f, 4200000, APP_RESPONSE_EVENT_TILT, true);
    assert(f->output.target_valid && f->output.target.sequence > 1);
    CHECK("explicit_cancel_needs_new_scope");
    fixture_destroy(f);
}

static void preemption(void)
{
    for (unsigned kind = 0; kind < 5; ++kind) {
        body_fixture_t *f = fixture_create();
        fixture_resolve(f, 1000000, APP_RESPONSE_EVENT_IDLE_LOOK, true);
        fixture_resolve(f, 1050000, APP_RESPONSE_EVENT_COUNT, true);
        if (kind == 0) f->context.voice = APP_RESPONSE_VOICE_LISTENING;
        if (kind == 1) f->context.user_control = true;
        if (kind == 2) f->context.companion.estop_latched = true;
        if (kind == 3) f->context.home = false;
        fixture_resolve(f, 1100000,
            kind == 4 ? APP_RESPONSE_EVENT_CANCEL : APP_RESPONSE_EVENT_COUNT, true);
        fixture_apply(f, 1100000);
        assert(!f->output.target_valid && f->preview.yaw_permille == 0);
        f->context.voice = APP_RESPONSE_VOICE_NONE;
        f->context.user_control = false;
        f->context.companion.estop_latched = false;
        f->context.home = true;
        fixture_resolve(f, 1150000, APP_RESPONSE_EVENT_COUNT, true);
        assert(!f->output.target_valid);
        fixture_destroy(f);
    }
    CHECK("listen_manual_estop_navigation_cancel_no_replay");
}

static void scopes_and_faults(void)
{
    body_fixture_t *f = fixture_create();
    fixture_resolve(f, 1000000, APP_RESPONSE_EVENT_TOUCH, true);
    f->attitude.epoch++;
    assert(app_body_response_update(&f->body, &f->response, &f->selected,
        &f->context.companion, &f->attitude, 1001000, &f->output));
    assert(f->output.state == APP_BODY_DATA);
    fixture_resolve(f, 1050000, APP_RESPONSE_EVENT_COUNT, true);
    assert(!f->output.target_valid);
    CHECK("flight_reanchor_cancels_response");
    fixture_destroy(f);
    f = fixture_create();
    fixture_resolve(f, 1000000, APP_RESPONSE_EVENT_TOUCH, true);
    f->context.companion.action_epoch++;
    assert(app_body_response_update(&f->body, &f->response, &f->selected,
        &f->context.companion, &f->attitude, 1001000, &f->output));
    assert(!f->output.target_valid);
    CHECK("wrong_action_epoch");
    fixture_destroy(f);
    f = fixture_create();
    fixture_resolve(f, 1000000, APP_RESPONSE_EVENT_TOUCH, true);
    assert(app_body_response_update(&f->body, &f->response, &f->selected,
        &f->context.companion, &f->attitude, 999000, &f->output));
    assert(f->output.state == APP_BODY_CLOCK);
    fixture_resolve(f, 1050000, APP_RESPONSE_EVENT_COUNT, true);
    assert(!f->output.target_valid);
    CHECK("backward_clock_no_replay");
    fixture_destroy(f);
    f = fixture_create();
    fixture_resolve(f, 1000000, APP_RESPONSE_EVENT_IDLE_LOOK, true);
    f->attitude.roll_deg = 61;
    assert(app_body_response_update(&f->body, &f->response, &f->selected,
        &f->context.companion, &f->attitude, 1001000, &f->output));
    assert(f->output.state == APP_BODY_DATA);
    CHECK("tilt_bounds");
    fixture_destroy(f);
}

static void configuration_and_wrap(void)
{
    body_fixture_t *f = fixture_create();
    app_body_response_config_t config;
    app_body_response_default_config(&config);
    config.max_offset_deg = NAN;
    assert(!app_body_response_init(&f->body, &config));
    app_body_response_default_config(&config);
    config.lease_us = 100001;
    assert(!app_body_response_init(&f->body, &config));
    app_body_response_default_config(&config);
    config.max_offset_deg = 2;
    assert(app_body_response_init(&f->body, &config));
    fixture_resolve(f, 1000000, APP_RESPONSE_EVENT_TOUCH, true);
    for (uint64_t t = 1050000; t <= 1250000; t += 50000)
        fixture_resolve(f, t, APP_RESPONSE_EVENT_COUNT, true);
    NEAR(f->output.offset_deg, 2);
    CHECK("configuration_units_and_limit");
    fixture_destroy(f);

    f = fixture_create();
    const uint64_t start = ((uint64_t)UINT32_MAX - 200) * 1000U;
    fixture_resolve(f, start, APP_RESPONSE_EVENT_TOUCH, true);
    for (uint64_t t = start + 50000; t <= start + 300000; t += 50000)
        fixture_resolve(f, t, APP_RESPONSE_EVENT_COUNT, true);
    assert(f->output.target_valid && f->output.target.issued_us == start + 300000);
    CHECK("millisecond_wrap_preserves_absolute_lease");
    fixture_destroy(f);

    f = fixture_create();
    fixture_resolve(f, 1000000, APP_RESPONSE_EVENT_TOUCH, true);
    f->body.current.anchor_deg = 179;
    for (uint64_t t = 1050000; t <= 1250000; t += 50000)
        fixture_resolve(f, t, APP_RESPONSE_EVENT_COUNT, true);
    NEAR(f->output.target.value, -176.5f);
    CHECK("heading_shortest_path_wrap");
    fixture_destroy(f);
}

static void permission_and_reply(void)
{
    body_fixture_t *f = fixture_create();
    f->context.companion.mode = APP_COMPANION_MODE_BERTH;
    fixture_resolve(f, 1000000, APP_RESPONSE_EVENT_TOUCH, true);
    assert(!f->output.target_valid);
    f->context.companion.mode = APP_COMPANION_MODE_TETHERED;
    fixture_resolve(f, 1050000, APP_RESPONSE_EVENT_COUNT, true);
    assert(!f->output.target_valid);
    CHECK("permission_change_needs_new_response");
    fixture_destroy(f);
    f = fixture_create();
    f->context.body_session_enabled=true;
    f->context.companion.mode=APP_COMPANION_MODE_TETHERED;
    f->context.companion.motion_allowed=true;
    f->context.voice = APP_RESPONSE_VOICE_REPLY;
    f->context.emotion = "happy";
    f->context.emotion_sequence = 1;
    fixture_resolve(f, 1000000, APP_RESPONSE_EVENT_COUNT, true);
    assert(!f->output.target_valid && f->selected.recipe == APP_RESPONSE_THINKING);
    f->context.audible = true;
    fixture_resolve(f, 1050000, APP_RESPONSE_EVENT_COUNT, true);
    assert(f->selected.body_enabled==f->output.target_valid);
    CHECK("reply_waits_for_local_audio");
    fixture_destroy(f);
}

static void song_scores(void)
{
    int16_t axis[3];
    assert(!app_body_song_sample(0,0,axis));
    assert(!app_body_song_sample(4,0,axis));
    assert(app_body_song_sample(1,0,axis) && axis[1]==240 && axis[2]==170);
    assert(app_body_song_sample(1,2549,axis) && axis[1]==240 && axis[2]==170);
    assert(app_body_song_sample(1,2550,axis) && axis[0]==0 && axis[1]==0 && axis[2]==0);
    assert(app_body_song_sample(1,4899,axis) && axis[0]==0 && axis[1]==0 && axis[2]==0);
    assert(app_body_song_sample(1,4900,axis) && axis[0]==140 && axis[1]==-240);
    assert(app_body_song_sample(1,7449,axis) && axis[1]==-240);
    assert(app_body_song_sample(1,7450,axis) && axis[0]==0 && axis[1]==0 && axis[2]==0);
    assert(app_body_song_sample(1,11899,axis) && axis[0]==0 && axis[1]==0 && axis[2]==0);
    assert(app_body_song_sample(1,11900,axis) && axis[1]==240);
    assert(app_body_song_sample(2,0,axis) && axis[0]==260);
    assert(app_body_song_sample(2,2999,axis) && axis[0]==260);
    assert(app_body_song_sample(2,3000,axis) && axis[0]==0 && axis[1]==0 && axis[2]==0);
    assert(app_body_song_sample(2,5799,axis) && axis[0]==0 && axis[1]==0 && axis[2]==0);
    assert(app_body_song_sample(2,5800,axis) && axis[2]==280);
    assert(app_body_song_sample(2,8799,axis) && axis[2]==280);
    assert(app_body_song_sample(2,8800,axis) && axis[0]==0 && axis[1]==0 && axis[2]==0);
    assert(app_body_song_sample(2,11600,axis) && axis[1]==220);
    assert(app_body_song_sample(2,14599,axis) && axis[1]==220);
    assert(app_body_song_sample(2,14600,axis) && axis[0]==0 && axis[1]==0 && axis[2]==0);
    assert(app_body_song_sample(2,15999,axis) && axis[0]==0 && axis[1]==0 && axis[2]==0);
    assert(app_body_song_sample(2,16000,axis) && axis[0]==260);
    assert(app_body_song_sample(3,0,axis) && axis[0]==310);
    assert(app_body_song_sample(3,2849,axis) && axis[0]==310);
    assert(app_body_song_sample(3,2850,axis) && axis[0]==0 && axis[1]==0 && axis[2]==0);
    assert(app_body_song_sample(3,5799,axis) && axis[0]==0 && axis[1]==0 && axis[2]==0);
    assert(app_body_song_sample(3,5800,axis) && axis[2]==330);
    assert(app_body_song_sample(3,8649,axis) && axis[2]==330);
    assert(app_body_song_sample(3,8650,axis) && axis[0]==0 && axis[1]==0 && axis[2]==0);
    assert(app_body_song_sample(3,11700,axis) && axis[1]==260);
    assert(app_body_song_sample(3,14549,axis) && axis[1]==260);
    assert(app_body_song_sample(3,14550,axis) && axis[0]==0 && axis[1]==0 && axis[2]==0);
    assert(app_body_song_sample(3,17699,axis) && axis[0]==0 && axis[1]==0 && axis[2]==0);
    assert(app_body_song_sample(3,17700,axis) && axis[0]==310);
    CHECK("three_song_scores_triple_drive_but_preserve_rest_durations");
}

static void delayed_and_replayed(void)
{
    body_fixture_t *f = fixture_create();
    fixture_resolve(f, 1000000, APP_RESPONSE_EVENT_TOUCH, true);
    app_response_snapshot_t *old = malloc(sizeof(*old));
    assert(old);
    *old = f->selected;
    fixture_resolve(f, 1150000, APP_RESPONSE_EVENT_COUNT, true);
    assert(!f->output.target_valid && f->output.state == APP_BODY_EXPIRED);
    CHECK("fresh_frame_after_deadline_cannot_revive");
    f->context.voice = APP_RESPONSE_VOICE_LISTENING;
    fixture_resolve(f, 1200000, APP_RESPONSE_EVENT_COUNT, true);
    assert(app_body_response_update(&f->body, &f->response, old,
        &f->context.companion, &f->attitude, 1200000, &f->output));
    const uint32_t revision = f->body.current.response_revision;
    assert(revision == f->selected.revision && !f->output.target_valid);
    CHECK("old_snapshot_cannot_reset_current_scope");
    free(old);
    fixture_destroy(f);

    f = fixture_create();
    fixture_resolve(f, 1000000, APP_RESPONSE_EVENT_TOUCH, true);
    app_body_response_config_t config;
    app_body_response_default_config(&config);
    assert(app_body_response_init(&f->body, &config));
    fixture_resolve(f, 1150000, APP_RESPONSE_EVENT_COUNT, true);
    assert(!f->output.target_valid);
    CHECK("late_first_frame_waits_for_new_response");
    fixture_destroy(f);
}

static void expressive_episode_phases(void)
{
    body_fixture_t *f=fixture_create();
    assert(app_response_enable_variation(&f->response,47U));
    fixture_resolve(f,1000000,APP_RESPONSE_EVENT_IDLE_LOOK,true);
    const uint32_t revision=f->selected.revision;
    const uint32_t timeline_revision=f->selected.expression.revision;
    uint64_t last_sequence=0;
    unsigned cues=0;
    for (uint64_t now=1000000;now<9300000;now+=50000) {
        fixture_resolve(f,now,APP_RESPONSE_EVENT_COUNT,true);
        fixture_apply(f,now);
        assert(f->selected.revision==revision && f->selected.expression.revision==timeline_revision);
        assert(f->selected.body_enabled && f->output.target_valid);
        assert(f->output.target.sequence>last_sequence && f->output.target.expires_us<=now+100000);
        last_sequence=f->output.target.sequence;
        cues|=1U<<f->selected.face_cue;
    }
    assert(cues==15U);
    fixture_resolve(f,9300000,APP_RESPONSE_EVENT_COUNT,true);
    assert(!f->output.target_valid);
    /* A new cue inside the post-action rest remains visual throughout. */
    fixture_resolve(f,20000000,APP_RESPONSE_EVENT_IDLE_LOOK,true);
    assert(!f->selected.body_enabled && !f->output.target_valid);
    fixture_resolve(f,20050000,APP_RESPONSE_EVENT_COUNT,true);
    assert(!f->output.target_valid);
    CHECK("four_face_phases_preserve_single_fresh_body_episode_and_rest_suppresses_candidate");
    fixture_destroy(f);
}

int main(void)
{
    mapping(); lease_and_cancel(); preemption(); scopes_and_faults();
    configuration_and_wrap(); permission_and_reply(); song_scores();
    delayed_and_replayed();
    expressive_episode_phases();
    puts("body_response: 20 groups passed");
    return 0;
}
