// SPDX-License-Identifier: Apache-2.0
#include "app_response.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

/* Large fixtures live outside host test function stacks. */
static app_response_t owner;
static app_response_context_t context;
static app_response_snapshot_t result, previous;
static app_response_event_t event;
static app_expression_motion_intent_t motion;

static void reset(void)
{
    assert(app_response_init(&owner));
    memset(&context, 0, sizeof(context));
    context.home = true;
    context.companion.mode = APP_COMPANION_MODE_BERTH;
    context.companion.expression = APP_COMPANION_EXPRESSION_SLEEPING;
    context.companion.action_epoch = 4U;
    context.voice_generation = 6U;
}

static void step(uint32_t now_ms)
{
    assert(app_response_update(&owner, &context, NULL, now_ms, &result));
    assert(result.contract_version == APP_RESPONSE_CONTRACT_VERSION);
}

static void send(app_response_event_kind_t kind, uint32_t sequence, uint32_t now_ms)
{
    event = (app_response_event_t) {
        .kind = kind, .sequence = sequence, .occurred_at_ms = now_ms,
        .action_epoch = context.companion.action_epoch,
        .voice_generation = context.voice_generation,
    };
    strcpy(event.emote, "happy");
    assert(app_response_update(&owner, &context, &event, now_ms, &result));
}

static void test_observed_dialogue_and_local_audio(void)
{
    reset();
    step(0U);
    assert(result.recipe == APP_RESPONSE_QUIET && strcmp(result.emote, "neutral") == 0);
    context.voice = APP_RESPONSE_VOICE_PREPARING;
    step(10U);
    assert(result.recipe == APP_RESPONSE_PREPARING);
    context.voice = APP_RESPONSE_VOICE_LISTENING;
    step(20U);
    assert(result.recipe == APP_RESPONSE_LISTENING && result.listening);
    context.voice = APP_RESPONSE_VOICE_THINKING;
    step(30U);
    assert(result.recipe == APP_RESPONSE_THINKING && !result.listening);
    previous = result;
    context.voice = APP_RESPONSE_VOICE_REPLY;
    context.emotion = "happy";
    step(40U);
    assert(result.recipe == APP_RESPONSE_THINKING && result.revision == previous.revision);
    context.audible = true;
    step(50U);
    assert(result.recipe == APP_RESPONSE_REPLY && strcmp(result.emote, "happy") == 0);
    assert(result.gesture == APP_RESPONSE_GESTURE_TAIL_WAG);
    previous = result;
    for (uint32_t t = 100U; t < 11000U; t += 50U) {
        step(t);
        assert(result.revision == previous.revision);
        assert(result.expression.revision == previous.expression.revision);
    }
    assert(result.expression.finished);
    assert(result.expression.finished);
    assert(!app_response_read_motion(&owner, &result, &context.companion, 11000U, &motion));
    context.voice = APP_RESPONSE_VOICE_LISTENING;
    step(10000U);
    assert(result.recipe == APP_RESPONSE_LISTENING && result.listening);
    puts("PASS dialogue phases, actual playback boundary, no restart, relistening");
}

static void test_preemption_never_resumes_old_event(void)
{
    reset();
    send(APP_RESPONSE_EVENT_PREVIEW, 1U, 10U);
    assert(result.event_result == APP_RESPONSE_ACCEPTED && result.recipe == APP_RESPONSE_PREVIEW);
    context.voice = APP_RESPONSE_VOICE_LISTENING;
    step(20U);
    assert(result.recipe == APP_RESPONSE_LISTENING);
    send(APP_RESPONSE_EVENT_TILT, 2U, 30U);
    assert(result.event_result == APP_RESPONSE_BUSY);
    context.voice = APP_RESPONSE_VOICE_NONE;
    step(40U);
    assert(result.recipe == APP_RESPONSE_QUIET);
    assert(app_response_update(&owner, &context, &event, 50U, &result));
    assert(result.event_result == APP_RESPONSE_DUPLICATE && result.recipe == APP_RESPONSE_QUIET);
    puts("PASS dialogue preempts preview; suppressed tilt and preview never replay");
}

static void test_cancel_blocks_late_audio_until_new_generation(void)
{
    reset();
    context.voice = APP_RESPONSE_VOICE_REPLY;
    context.audible = true;
    context.emotion = "happy";
    step(0U);
    previous = result;
    send(APP_RESPONSE_EVENT_CANCEL, 1U, 100U);
    assert(result.recipe == APP_RESPONSE_QUIET);
    step(150U);
    assert(result.recipe == APP_RESPONSE_QUIET);
    assert(!app_response_read_motion(&owner, &previous, &context.companion, 150U, &motion));
    ++context.voice_generation;
    context.voice = APP_RESPONSE_VOICE_LISTENING;
    step(200U);
    assert(result.recipe == APP_RESPONSE_LISTENING);
    puts("PASS cancel revokes old response; same-generation audio stays cancelled");
}

static void test_navigation_cancels_generation(void)
{
    reset();
    context.voice = APP_RESPONSE_VOICE_REPLY;
    context.audible = true;
    context.emotion = "happy";
    step(0U);
    context.home = false;
    step(10U);
    assert(result.recipe == APP_RESPONSE_HIDDEN && !result.visible);
    context.home = true;
    step(20U);
    assert(result.recipe == APP_RESPONSE_QUIET);
    ++context.voice_generation;
    step(30U);
    assert(result.recipe == APP_RESPONSE_REPLY);
    puts("PASS leave and return never resurrect late conversation frames");
}

static void test_scope_age_and_sequence(void)
{
    reset();
    send(APP_RESPONSE_EVENT_TOUCH, 1U, 100U);
    assert(result.event_result == APP_RESPONSE_ACCEPTED);
    previous = result;
    assert(app_response_update(&owner, &context, &event, 101U, &result));
    assert(result.event_result == APP_RESPONSE_DUPLICATE && result.revision == previous.revision);
    event.sequence = 2U;
    assert(app_response_update(&owner, &context, &event, 601U, &result));
    assert(result.event_result == APP_RESPONSE_STALE);
    event.occurred_at_ms = 602U;
    ++event.action_epoch;
    assert(app_response_update(&owner, &context, &event, 602U, &result));
    assert(result.event_result == APP_RESPONSE_WRONG_SCOPE);
    event.action_epoch = context.companion.action_epoch;
    ++event.voice_generation;
    assert(app_response_update(&owner, &context, &event, 602U, &result));
    assert(result.event_result == APP_RESPONSE_WRONG_SCOPE);
    event.voice_generation = context.voice_generation;
    event.occurred_at_ms = 700U;
    assert(app_response_update(&owner, &context, &event, 650U, &result));
    assert(result.event_result == APP_RESPONSE_STALE);
    puts("PASS duplicates, age, future timestamps and both generations");
}

static void test_cooldown_and_finite_end(void)
{
    reset();
    send(APP_RESPONSE_EVENT_TOUCH, 1U, 100U);
    previous = result;
    send(APP_RESPONSE_EVENT_TOUCH, 2U, 500U);
    assert(result.event_result == APP_RESPONSE_COOLDOWN && result.revision == previous.revision);
    step(1800U);
    assert(result.recipe == APP_RESPONSE_QUIET);
    send(APP_RESPONSE_EVENT_TOUCH, 3U, 3100U);
    assert(result.event_result == APP_RESPONSE_ACCEPTED);
    step(4800U);
    assert(result.recipe == APP_RESPONSE_QUIET);
    send(APP_RESPONSE_EVENT_PREVIEW, 4U, 4900U);
    step(4900U + APP_RESPONSE_PREVIEW_MS);
    assert(result.recipe == APP_RESPONSE_QUIET);
    puts("PASS finite cue and gallery completion; touch cooldown boundary");
}

static void test_event_priority_and_manual_control(void)
{
    reset();
    send(APP_RESPONSE_EVENT_IDLE_LOOK, 1U, 0U);
    assert(result.recipe == APP_RESPONSE_IDLE_LOOK);
    send(APP_RESPONSE_EVENT_TILT, 2U, 10U);
    assert(result.recipe == APP_RESPONSE_ATTEND);
    send(APP_RESPONSE_EVENT_TOUCH, 3U, 20U);
    assert(result.recipe == APP_RESPONSE_ACKNOWLEDGE);
    send(APP_RESPONSE_EVENT_PREVIEW, 4U, 30U);
    assert(result.recipe == APP_RESPONSE_PREVIEW);
    send(APP_RESPONSE_EVENT_IDLE_LOOK, 5U, 40U);
    assert(result.event_result == APP_RESPONSE_BUSY && result.recipe == APP_RESPONSE_PREVIEW);
    context.user_control = true;
    step(50U);
    assert(result.recipe == APP_RESPONSE_USER_CONTROL);
    context.user_control = false;
    step(60U);
    assert(result.recipe == APP_RESPONSE_QUIET);
    puts("PASS single winner across idle, tilt, touch, preview and manual takeover");
}

static void test_safety_and_motion_lifetime(void)
{
    reset();
    send(APP_RESPONSE_EVENT_TOUCH, 1U, 0U);
    step(300U);
    assert(!app_response_read_motion(&owner, &result, &context.companion, 300U, &motion));
    context.companion.mode = APP_COMPANION_MODE_PREVIEW;
    assert(!app_response_read_motion(&owner, &result, &context.companion, 300U, &motion));
    context.companion.mode = APP_COMPANION_MODE_TETHERED;
    context.companion.motion_allowed = true;
    assert(app_response_read_motion(&owner, &result, &context.companion, 300U, &motion));
    assert(motion.axis[1] != 0);
    assert(!app_response_read_motion(&owner, &result, &context.companion, 400U, &motion));
    assert(motion.axis[0] == 0 && motion.axis[1] == 0 && motion.axis[2] == 0);
    previous = result;
    context.companion.sensor_stale = true;
    assert(!app_response_read_motion(&owner, &previous, &context.companion, 301U, &motion));
    step(301U);
    assert(result.recipe == APP_RESPONSE_SAFETY);
    context.companion.estop_latched = true;
    context.companion.sensor_stale = false;
    step(302U);
    assert(result.recipe == APP_RESPONSE_SAFETY);
    context.companion.estop_latched = false;
    ++context.companion.action_epoch;
    step(303U);
    assert(result.recipe == APP_RESPONSE_QUIET);
    assert(!app_response_read_motion(&owner, &previous, &context.companion, 303U, &motion));
    puts("PASS berth/preview gate, 100ms expiry, independent locks, epoch invalidation");
}

static void test_immutable_event_copy_and_scope_change(void)
{
    reset();
    send(APP_RESPONSE_EVENT_PREVIEW, 1U, 0U);
    strcpy(event.emote, "sad");
    step(50U);
    assert(strcmp(result.emote, "happy") == 0);
    ++context.companion.action_epoch;
    step(100U);
    assert(result.recipe == APP_RESPONSE_QUIET);
    send(APP_RESPONSE_EVENT_PREVIEW, 2U, 150U);
    ++context.voice_generation;
    step(200U);
    assert(result.recipe == APP_RESPONSE_QUIET);
    puts("PASS copied event ownership; action and conversation changes revoke previews");
}

static void test_reply_semantics_and_motion(void)
{
    reset();
    context.voice = APP_RESPONSE_VOICE_REPLY;
    context.audible = true;
    context.companion.mode = APP_COMPANION_MODE_TETHERED;
    context.companion.motion_allowed = true;
    context.emotion = "happy";
    step(0U);
    step(300U);
    assert(!app_response_read_motion(&owner, &result, &context.companion, 300U, &motion));
    context.emotion = "confused";
    step(400U);
    assert(result.gesture == APP_RESPONSE_GESTURE_LOOK);
    context.emotion = "winking";
    step(500U);
    assert(result.gesture == APP_RESPONSE_GESTURE_SWAY);
    assert(!app_response_read_motion(&owner, &result, &context.companion, 500U, &motion));
    context.emotion = "sad";
    step(600U);
    assert(result.gesture == APP_RESPONSE_GESTURE_SETTLE);
    assert(!app_response_read_motion(&owner, &result, &context.companion, 600U, &motion));
    context.emotion = NULL;
    step(700U);
    assert(strcmp(result.emote, "neutral") == 0);
    puts("PASS shared emotion-to-gesture semantics and future-adapter zero intent");
}

static void test_clock_and_sequence_wrap(void)
{
    reset();
    send(APP_RESPONSE_EVENT_TOUCH, UINT32_MAX, UINT32_MAX - 99U);
    assert(result.event_result == APP_RESPONSE_ACCEPTED);
    step(200U);
    assert(result.recipe == APP_RESPONSE_ACKNOWLEDGE);
    step(1600U);
    assert(result.recipe == APP_RESPONSE_QUIET);
    send(APP_RESPONSE_EVENT_TOUCH, 0U, 2900U);
    assert(result.event_result == APP_RESPONSE_ACCEPTED);
    send(APP_RESPONSE_EVENT_TOUCH, UINT32_MAX, 3000U);
    assert(result.event_result == APP_RESPONSE_DUPLICATE);
    puts("PASS millisecond and event-sequence rollover");
}

static void test_complete_shared_emotion_vocabulary(void)
{
    static const struct {
        const char *name;
        app_response_gesture_t gesture;
    } vocabulary[] = {
        {"happy", APP_RESPONSE_GESTURE_TAIL_WAG}, {"laughing", APP_RESPONSE_GESTURE_TAIL_WAG},
        {"funny", APP_RESPONSE_GESTURE_TAIL_WAG}, {"loving", APP_RESPONSE_GESTURE_TAIL_WAG},
        {"confident", APP_RESPONSE_GESTURE_TAIL_WAG}, {"delicious", APP_RESPONSE_GESTURE_TAIL_WAG},
        {"relaxed", APP_RESPONSE_GESTURE_LOOK}, {"embarrassed", APP_RESPONSE_GESTURE_SWAY},
        {"winking", APP_RESPONSE_GESTURE_SWAY}, {"beat_swing", APP_RESPONSE_GESTURE_SWAY},
        {"sad", APP_RESPONSE_GESTURE_SETTLE}, {"crying", APP_RESPONSE_GESTURE_SETTLE},
        {"sleepy", APP_RESPONSE_GESTURE_SETTLE}, {"tried", APP_RESPONSE_GESTURE_SETTLE},
        {"thinking", APP_RESPONSE_GESTURE_LOOK}, {"confused", APP_RESPONSE_GESTURE_LOOK},
        {"question", APP_RESPONSE_GESTURE_LOOK}, {"surprised", APP_RESPONSE_GESTURE_LOOK},
        {"shocked", APP_RESPONSE_GESTURE_LOOK}, {"silly", APP_RESPONSE_GESTURE_LOOK},
        {"look_left", APP_RESPONSE_GESTURE_LOOK}, {"look_right", APP_RESPONSE_GESTURE_LOOK},
        {"look_around", APP_RESPONSE_GESTURE_LOOK}, {"angry", APP_RESPONSE_GESTURE_SWAY},
        {"neutral", APP_RESPONSE_GESTURE_NONE}, {"idle", APP_RESPONSE_GESTURE_NONE},
        {"insert", APP_RESPONSE_GESTURE_NONE}, {"eat", APP_RESPONSE_GESTURE_NONE},
    };
    reset();
    context.voice = APP_RESPONSE_VOICE_REPLY;
    context.audible = true;
    for (size_t i = 0U; i < sizeof(vocabulary) / sizeof(vocabulary[0]); ++i) {
        context.emotion = vocabulary[i].name;
        step((uint32_t)i * 100U);
        assert(strcmp(result.emote, vocabulary[i].name) == 0);
        assert(result.gesture == vocabulary[i].gesture);
    }
    puts("PASS all DeskBot emotion names retain visual identity and gesture family");
}

static void test_invalid_arguments(void)
{
    reset();
    assert(!app_response_init(NULL));
    assert(!app_response_update(NULL, &context, NULL, 0U, &result));
    assert(!app_response_update(&owner, NULL, NULL, 0U, &result));
    assert(!app_response_update(&owner, &context, NULL, 0U, NULL));
    event = (app_response_event_t) {.kind = APP_RESPONSE_EVENT_COUNT};
    assert(app_response_update(&owner, &context, &event, 0U, &result));
    assert(result.event_result == APP_RESPONSE_INVALID_EVENT);
    event.kind = APP_RESPONSE_EVENT_PREVIEW;
    memset(event.emote, 'x', sizeof(event.emote));
    assert(app_response_update(&owner, &context, &event, 0U, &result));
    assert(result.event_result == APP_RESPONSE_INVALID_EVENT);
    assert(strcmp(app_response_recipe_name((app_response_recipe_t)99), "unknown") == 0);
    assert(strcmp(app_response_gesture_name((app_response_gesture_t)99), "unknown") == 0);
    assert(app_expression_timeline_duration_ms((app_expression_clip_t)99) == 0U);
    puts("PASS bounded strings, invalid tokens, pointers, enums and clip lookup");
}

static void test_repeated_emotion_cue_and_quiet_cadence(void)
{
    reset();
    step(UINT32_MAX - 99U);
    previous = result;
    step(3499U);
    assert(result.revision == previous.revision);
    step(3500U);
    assert(result.revision == previous.revision + 1U && result.gesture == APP_RESPONSE_GESTURE_NONE);
    assert(!app_response_read_motion(&owner, &result, &context.companion, 3500U, &motion));
    previous = result;
    step(8299U);
    assert(result.revision == previous.revision);
    step(8300U);
    assert(result.revision == previous.revision + 1U);
    context.voice = APP_RESPONSE_VOICE_REPLY;
    context.audible = true;
    context.emotion = "neutral";
    context.emotion_sequence = UINT32_MAX;
    step(8400U);
    previous = result;
    step(20000U);
    assert(result.revision == previous.revision); /* No quiet timer during speech. */
    context.emotion_sequence = 0U;
    step(20050U);
    assert(result.revision == previous.revision + 1U); /* A new same-name cue replays. */
    previous = result;
    step(20100U);
    assert(result.revision == previous.revision);
    context.voice = APP_RESPONSE_VOICE_LISTENING;
    step(20200U);
    assert(strcmp(result.emote, "neutral") == 0 && result.listening);
    previous = result;
    step(40000U);
    assert(result.revision == previous.revision && result.listening);
    context.voice = APP_RESPONSE_VOICE_NONE;
    step(40050U);
    previous = result;
    step(43249U);
    assert(result.revision == previous.revision); /* Fresh wait after a conversation. */
    step(43250U);
    assert(result.revision == previous.revision + 1U);
    context.home = false;
    step(43300U);
    previous = result;
    step(100000U);
    assert(result.revision == previous.revision && !result.visible);
    context.home = true;
    step(100050U);
    previous = result;
    step(101000U);
    assert(result.revision == previous.revision);
    step(200000U);
    assert(result.revision == previous.revision + 1U); /* No catch-up replay burst. */
    puts("PASS same-name cue replay, quiet cadence, rollover, priority, menu and missed-time isolation");
}

static void test_expressive_body_variation_and_cooldown(void)
{
    reset();
    assert(app_response_enable_variation(&owner, 17U));
    assert(!app_response_enable_variation(&owner, 17U));
    context.companion.mode = APP_COMPANION_MODE_TETHERED;
    context.companion.motion_allowed = true;
    event=(app_response_event_t){.kind=APP_RESPONSE_EVENT_IDLE_LOOK,.sequence=1U,
        .occurred_at_ms=0U,.action_epoch=context.companion.action_epoch,
        .voice_generation=context.voice_generation};
    strcpy(event.emote,"look_left");
    assert(app_response_update(&owner,&context,&event,0U,&result));
    assert(result.body_enabled && result.gesture==APP_RESPONSE_GESTURE_LOOK &&
        strcmp(result.face_emote,"look_left")==0 && result.face_cue==0U);
    step(1000U);
    assert(app_response_read_motion(&owner,&result,&context.companion,1000U,&motion));
    previous=result;
    step(2700U);
    assert(result.revision==previous.revision && result.face_cue==1U &&
        strcmp(result.face_emote,"question")==0);
    assert(app_response_read_motion(&owner,&result,&context.companion,2700U,&motion));
    step(4500U);
    assert(result.revision==previous.revision && result.face_cue==2U &&
        strcmp(result.face_emote,"look_right")==0);
    assert(app_response_read_motion(&owner,&result,&context.companion,4500U,&motion));
    step(7200U);
    assert(result.revision==previous.revision && result.face_cue==3U &&
        strcmp(result.face_emote,"relaxed")==0);

    /* A face-only idle beat is finite and never emits an actuator request. */
    reset();
    assert(app_response_enable_variation(&owner, 31U));
    context.companion.mode=APP_COMPANION_MODE_TETHERED;
    context.companion.motion_allowed=true;
    event=(app_response_event_t){.kind=APP_RESPONSE_EVENT_IDLE_LOOK,.sequence=1U,
        .occurred_at_ms=100U,.action_epoch=context.companion.action_epoch,
        .voice_generation=context.voice_generation};
    strcpy(event.emote,"winking");
    assert(app_response_update(&owner,&context,&event,100U,&result));
    assert(result.duration_ms==2600U && !result.body_enabled &&
        result.gesture==APP_RESPONSE_GESTURE_NONE && strcmp(result.emote,"winking")==0);
    assert(!app_response_read_motion(&owner,&result,&context.companion,200U,&motion));

    /* Event-derived variation picks both action and face-only acknowledgment. */
    unsigned body=0U, face_only=0U;
    for (uint32_t seed=1U; seed<=24U; ++seed) {
        reset();
        assert(app_response_enable_variation(&owner,seed));
        context.companion.mode=APP_COMPANION_MODE_TETHERED;
        context.companion.motion_allowed=true;
        event=(app_response_event_t){.kind=APP_RESPONSE_EVENT_TOUCH,.sequence=3U,
            .occurred_at_ms=100U,.action_epoch=context.companion.action_epoch,
            .voice_generation=context.voice_generation};
        assert(app_response_update(&owner,&context,&event,100U,&result));
        assert(result.recipe==APP_RESPONSE_ACKNOWLEDGE && result.duration_ms>0U);
        if (result.body_enabled) {
            assert(result.gesture==APP_RESPONSE_GESTURE_TAIL_WAG);
            ++body;
        } else {
            assert(result.gesture==APP_RESPONSE_GESTURE_NONE &&
                !app_response_read_motion(&owner,&result,&context.companion,200U,&motion));
            ++face_only;
        }
    }
    assert(body && face_only);
    reset();
    assert(app_response_enable_variation(&owner,47U));
    context.companion.mode=APP_COMPANION_MODE_TETHERED;
    context.companion.motion_allowed=true;
    event=(app_response_event_t){.kind=APP_RESPONSE_EVENT_IDLE_LOOK,.sequence=1U,
        .occurred_at_ms=0U,.action_epoch=context.companion.action_epoch,
        .voice_generation=context.voice_generation};
    strcpy(event.emote,"beat_swing");
    assert(app_response_update(&owner,&context,&event,0U,&result));
    const uint32_t revision=result.revision;
    unsigned phase_mask=0;
    for (uint32_t now=0;now<10800;now+=50) {
        step(now);
        assert(result.revision==revision && result.body_enabled);
        phase_mask |= 1U<<result.face_cue;
    }
    assert(phase_mask==31U && strcmp(result.face_emote,"relaxed")==0);
    puts("PASS expression phases stay inside one body episode; frozen event choices include face-only moments");
}

static void varied_idle(uint32_t sequence, uint32_t now, const char *emote)
{
    event=(app_response_event_t){.kind=APP_RESPONSE_EVENT_IDLE_LOOK,.sequence=sequence,
        .occurred_at_ms=now,.action_epoch=context.companion.action_epoch,
        .voice_generation=context.voice_generation};
    strcpy(event.emote,emote);
    assert(app_response_update(&owner,&context,&event,now,&result));
    assert(result.event_result==APP_RESPONSE_ACCEPTED);
}

static void test_body_cadence_and_voice_identity(void)
{
    reset();
    assert(app_response_enable_variation(&owner,29U));
    context.companion.mode=APP_COMPANION_MODE_TETHERED;
    context.companion.motion_allowed=true;
    varied_idle(1U,0U,"look_right");
    assert(result.body_enabled);
    step(8300U);
    varied_idle(2U,18000U,"look_left");
    assert(!result.body_enabled); /* 45 s after the planned finish, not after start. */
    const uint32_t revision=result.revision;
    step(20000U);
    assert(result.revision==revision && !result.body_enabled);
    step(26300U);
    varied_idle(3U,60000U,"beat_swing");
    assert(result.body_enabled);
    step(70800U);
    varied_idle(4U,120000U,"look_left");
    assert(!result.body_enabled); /* At most two body choices before a rest. */
    step(128300U);
    varied_idle(5U,180000U,"look_right");
    assert(result.body_enabled);
    context.voice=APP_RESPONSE_VOICE_LISTENING;
    step(180050U);
    assert(result.recipe==APP_RESPONSE_LISTENING && !result.body_enabled && result.listening);
    context.voice=APP_RESPONSE_VOICE_REPLY;
    context.audible=true;
    static const char *const emotions[]={"happy","sad","crying","thinking","angry","question","neutral"};
    for (unsigned i=0;i<sizeof(emotions)/sizeof(emotions[0]);++i) {
        context.emotion=emotions[i]; ++context.emotion_sequence;
        step(180100U+i*50U);
        assert(result.recipe==APP_RESPONSE_REPLY && !result.body_enabled &&
            strcmp(result.emote,emotions[i])==0 && strcmp(result.face_emote,emotions[i])==0);
        assert(!app_response_read_motion(&owner,&result,&context.companion,180100U+i*50U,&motion));
    }
    puts("PASS 45-second post-action rest, two-action streak cap, no delayed revival and exact spoken-emotion identity");
}

static void test_explicit_phone_performance(void)
{
    reset();
    assert(app_response_enable_variation(&owner,1234U));
    context.companion.mode=APP_COMPANION_MODE_TETHERED;
    context.companion.motion_allowed=true;
    send(APP_RESPONSE_EVENT_PERFORM_LOOK,1,1000);
    assert(result.priority==APP_RESPONSE_PRIORITY_PREVIEW && result.body_enabled && result.duration_ms==8300);
    const uint32_t revision=result.revision;
    step(5500);
    assert(result.revision==revision && result.face_cue==2);
    app_response_cancel_performance(&owner);step(5600);
    assert(result.priority!=APP_RESPONSE_PRIORITY_PREVIEW);
    send(APP_RESPONSE_EVENT_PERFORM_SWAY,2,5650);
    assert(result.body_enabled && result.duration_ms==10800 && result.priority==APP_RESPONSE_PRIORITY_PREVIEW);
    /* Explicit actions do not inherit natural play's rest/random omission. */
    context.voice=APP_RESPONSE_VOICE_LISTENING;step(5700);
    assert(result.recipe==APP_RESPONSE_LISTENING && !result.body_enabled);
    context.voice=APP_RESPONSE_VOICE_NONE;step(5800);
    assert(result.recipe!=APP_RESPONSE_IDLE_LOOK);
    context.body_session_enabled=true;
    send(APP_RESPONSE_EVENT_PERFORM_BUBBLE,3,5900);
    const uint32_t bubble_revision=result.revision;
    step(7000);
    assert(result.revision==bubble_revision && result.recipe==APP_RESPONSE_IDLE_LOOK);
    context.completed_body_revision=bubble_revision;step(7020);
    assert(result.revision==bubble_revision && result.recipe==APP_RESPONSE_IDLE_LOOK);
    step(20020);assert(result.recipe!=APP_RESPONSE_IDLE_LOOK);
    send(APP_RESPONSE_EVENT_PERFORM_PEEK,4,20100);
    assert(result.priority==APP_RESPONSE_PRIORITY_PREVIEW && !strcmp(result.emote,"angry"));
    context.completed_body_revision=result.revision;step(20120);
    assert(result.recipe==APP_RESPONSE_IDLE_LOOK);
    context.body_busy=true;send(APP_RESPONSE_EVENT_PERFORM_LOOK,5,20200);
    assert(result.recipe==APP_RESPONSE_IDLE_LOOK && !result.body_enabled);
    context.body_busy=false;step(20220);assert(!result.body_enabled);
    context.voice=APP_RESPONSE_VOICE_REPLY;context.audible=true;
    context.emotion="sad";++context.emotion_sequence;step(20300);
    assert(result.recipe==APP_RESPONSE_REPLY && !strcmp(result.emote,"sad"));
    puts("PASS finite independent visuals, body busy discard, no delayed revival and exact dialogue emotion");
}

static void test_voice_body_session_semantics(void)
{
    reset();
    assert(app_response_enable_variation(&owner,1234U));
    context.companion.mode=APP_COMPANION_MODE_TETHERED;
    context.companion.motion_allowed=true;
    context.voice=APP_RESPONSE_VOICE_REPLY;
    context.audible=true;
    context.emotion="happy";
    context.emotion_sequence=1U;
    assert(app_response_update(&owner,&context,NULL,100U,&result));
    assert(result.recipe==APP_RESPONSE_REPLY && !result.body_enabled);
    context.body_session_enabled=true;
    bool saw_motion=false,saw_face_only=false;
    for (uint32_t sequence=1;sequence<24;++sequence) {
        reset();assert(app_response_enable_variation(&owner,sequence));
        context.companion.mode=APP_COMPANION_MODE_TETHERED;
        context.companion.motion_allowed=true;
        context.voice=APP_RESPONSE_VOICE_REPLY;context.audible=true;
        context.body_session_enabled=true;context.emotion="happy";
        context.voice_generation=8U;context.emotion_sequence=sequence;
        assert(app_response_update(&owner,&context,NULL,100U,&result));
        assert(result.recipe==APP_RESPONSE_REPLY && result.duration_ms==10800U);
        app_expression_motion_intent_t motion;
        if (result.body_enabled) {
            assert(app_response_read_motion(&owner,&result,&context.companion,150U,&motion));
            saw_motion=true;
        } else saw_face_only=true;
    }
    assert(saw_motion && saw_face_only);
    context.voice=APP_RESPONSE_VOICE_LISTENING;
    assert(app_response_update(&owner,&context,NULL,1000U,&result));
    assert(!result.body_enabled && result.listening);
    puts("PASS speech remains face-only by default; enabled sessions vary sparse body reactions and stop during listening");
}

int main(void)
{
    test_observed_dialogue_and_local_audio();
    test_preemption_never_resumes_old_event();
    test_cancel_blocks_late_audio_until_new_generation();
    test_navigation_cancels_generation();
    test_scope_age_and_sequence();
    test_cooldown_and_finite_end();
    test_event_priority_and_manual_control();
    test_safety_and_motion_lifetime();
    test_immutable_event_copy_and_scope_change();
    test_reply_semantics_and_motion();
    test_clock_and_sequence_wrap();
    test_complete_shared_emotion_vocabulary();
    test_invalid_arguments();
    test_repeated_emotion_cue_and_quiet_cadence();
    test_expressive_body_variation_and_cooldown();
    test_body_cadence_and_voice_identity();
    test_explicit_phone_performance();
    test_voice_body_session_semantics();
    printf("app_response: 18 scenario groups passed; owner=%zu bytes, context=%zu bytes, snapshot=%zu bytes\n",
        sizeof(owner), sizeof(context), sizeof(result));
    return 0;
}
