// SPDX-License-Identifier: Apache-2.0
#include "app_response.h"
#include <stddef.h>
#include <string.h>

typedef struct {
    app_response_recipe_t recipe;
    app_response_priority_t priority;
    app_response_gesture_t gesture;
    app_expression_clip_t clip;
    const char *emote;
    uint32_t duration_ms;
    uint32_t sequence;
    bool listening;
} selection_t;

typedef struct {
    const char *emotion;
    app_response_gesture_t gesture;
    app_expression_clip_t clip;
} emotion_recipe_t;

static uint32_t variation_key(const app_response_event_t *event)
{
    uint32_t value = event->sequence ^ event->occurred_at_ms ^
        (event->action_epoch * UINT32_C(0x9e3779b9)) ^
        (event->voice_generation * UINT32_C(0x85ebca6b));
    value ^= value >> 16;
    value *= UINT32_C(0x7feb352d);
    value ^= value >> 15;
    value *= UINT32_C(0x846ca68b);
    return value ^ (value >> 16);
}

static const emotion_recipe_t emotion_recipes[] = {
    {"happy", APP_RESPONSE_GESTURE_TAIL_WAG, APP_EXPRESSION_CLIP_IDLE_SWAY},
    {"laughing", APP_RESPONSE_GESTURE_TAIL_WAG, APP_EXPRESSION_CLIP_IDLE_SWAY},
    {"funny", APP_RESPONSE_GESTURE_TAIL_WAG, APP_EXPRESSION_CLIP_IDLE_SWAY},
    {"loving", APP_RESPONSE_GESTURE_TAIL_WAG, APP_EXPRESSION_CLIP_IDLE_SWAY},
    {"confident", APP_RESPONSE_GESTURE_TAIL_WAG, APP_EXPRESSION_CLIP_IDLE_SWAY},
    {"delicious", APP_RESPONSE_GESTURE_TAIL_WAG, APP_EXPRESSION_CLIP_IDLE_SWAY},
    {"thinking", APP_RESPONSE_GESTURE_LOOK, APP_EXPRESSION_CLIP_IDLE_LOOK},
    {"relaxed", APP_RESPONSE_GESTURE_LOOK, APP_EXPRESSION_CLIP_IDLE_LOOK},
    {"confused", APP_RESPONSE_GESTURE_LOOK, APP_EXPRESSION_CLIP_IDLE_LOOK},
    {"question", APP_RESPONSE_GESTURE_LOOK, APP_EXPRESSION_CLIP_IDLE_LOOK},
    {"surprised", APP_RESPONSE_GESTURE_LOOK, APP_EXPRESSION_CLIP_IDLE_LOOK},
    {"shocked", APP_RESPONSE_GESTURE_LOOK, APP_EXPRESSION_CLIP_IDLE_LOOK},
    {"silly", APP_RESPONSE_GESTURE_LOOK, APP_EXPRESSION_CLIP_IDLE_LOOK},
    {"look_left", APP_RESPONSE_GESTURE_LOOK, APP_EXPRESSION_CLIP_IDLE_LOOK},
    {"look_right", APP_RESPONSE_GESTURE_LOOK, APP_EXPRESSION_CLIP_IDLE_LOOK},
    {"look_around", APP_RESPONSE_GESTURE_LOOK, APP_EXPRESSION_CLIP_IDLE_LOOK},
    {"embarrassed", APP_RESPONSE_GESTURE_SWAY, APP_EXPRESSION_CLIP_IDLE_SWAY},
    {"winking", APP_RESPONSE_GESTURE_SWAY, APP_EXPRESSION_CLIP_IDLE_SWAY},
    {"beat_swing", APP_RESPONSE_GESTURE_SWAY, APP_EXPRESSION_CLIP_IDLE_SWAY},
    {"angry", APP_RESPONSE_GESTURE_SWAY, APP_EXPRESSION_CLIP_IDLE_SWAY},
    {"sad", APP_RESPONSE_GESTURE_SETTLE, APP_EXPRESSION_CLIP_SOFT_SETTLE},
    {"crying", APP_RESPONSE_GESTURE_SETTLE, APP_EXPRESSION_CLIP_SOFT_SETTLE},
    {"sleepy", APP_RESPONSE_GESTURE_SETTLE, APP_EXPRESSION_CLIP_SOFT_SETTLE},
    {"tried", APP_RESPONSE_GESTURE_SETTLE, APP_EXPRESSION_CLIP_SOFT_SETTLE},
};

static void select_reply_gesture(selection_t *selection)
{
    for (size_t i = 0U; i < sizeof(emotion_recipes) / sizeof(emotion_recipes[0]); ++i) {
        if (strcmp(selection->emote, emotion_recipes[i].emotion) == 0) {
            selection->gesture = emotion_recipes[i].gesture;
            selection->clip = emotion_recipes[i].clip;
            break;
        }
    }
    selection->duration_ms = selection->clip == APP_EXPRESSION_CLIP_QUIET ? 0U
        : app_expression_timeline_duration_ms(selection->clip);
}

static bool valid_emote(const char *name)
{
    if (!name) return false;
    for (size_t i = 0U; i < APP_RESPONSE_EMOTE_BYTES; ++i) {
        const char c = name[i];
        if (!c) return i != 0U;
        if (!((c >= 'a' && c <= 'z') || c == '_')) return false;
    }
    return false;
}

static uint32_t cooldown_ms(app_response_event_kind_t kind)
{
    switch (kind) {
    case APP_RESPONSE_EVENT_TOUCH: return 3000U;
    case APP_RESPONSE_EVENT_TILT: return 4000U;
    case APP_RESPONSE_EVENT_IDLE_LOOK: return 18000U;
    default: return 0U;
    }
}

static selection_t base_selection(const app_response_t *owner,
    const app_response_context_t *context, uint32_t now_ms)
{
    selection_t selection = {
        .recipe = APP_RESPONSE_QUIET, .priority = APP_RESPONSE_PRIORITY_QUIET,
        .gesture = APP_RESPONSE_GESTURE_NONE, .clip = APP_EXPRESSION_CLIP_QUIET,
        .emote = "neutral",
    };
    if (!context->home) {
        selection.recipe = APP_RESPONSE_HIDDEN;
        selection.priority = APP_RESPONSE_PRIORITY_HIDDEN;
    } else if (context->companion.safety_blocked || context->companion.estop_latched ||
               context->companion.sensor_stale) {
        selection.recipe = APP_RESPONSE_SAFETY;
        selection.priority = APP_RESPONSE_PRIORITY_SAFETY;
        selection.emote = "shocked";
    } else if (context->user_control) {
        selection.recipe = APP_RESPONSE_USER_CONTROL;
        selection.priority = APP_RESPONSE_PRIORITY_USER;
        selection.emote = "neutral";
    } else if (context->voice != APP_RESPONSE_VOICE_NONE && !owner->voice_blocked) {
        selection.priority = APP_RESPONSE_PRIORITY_DIALOGUE;
        switch (context->voice) {
        case APP_RESPONSE_VOICE_PREPARING:
            selection.recipe = APP_RESPONSE_PREPARING;
            selection.emote = "neutral";
            break;
        case APP_RESPONSE_VOICE_LISTENING:
            selection.recipe = APP_RESPONSE_LISTENING;
            selection.listening = true;
            break;
        case APP_RESPONSE_VOICE_REPLY:
            if (context->audible) {
                selection.recipe = APP_RESPONSE_REPLY;
                selection.emote = valid_emote(context->emotion) ? context->emotion : "neutral";
                selection.sequence = context->emotion_sequence;
                select_reply_gesture(&selection);
                break;
            }
            /* The local audio owner has not played a sample yet. */
            /* fall through */
        case APP_RESPONSE_VOICE_THINKING:
            selection.recipe = APP_RESPONSE_THINKING;
            selection.emote = "thinking";
            break;
        default: break;
        }
    } else if (context->companion.startled) {
        selection.recipe = APP_RESPONSE_SAFETY;
        selection.priority = APP_RESPONSE_PRIORITY_SAFETY;
        selection.emote = "shocked";
    } else if (context->companion.mode == APP_COMPANION_MODE_BERTH &&
               context->comfort != APP_RESPONSE_COMFORT_NONE) {
        const bool dizzy = context->comfort == APP_RESPONSE_COMFORT_DIZZY;
        selection.recipe = dizzy ? APP_RESPONSE_DIZZY : APP_RESPONSE_RELIEVED;
        selection.priority = APP_RESPONSE_PRIORITY_TOUCH;
        selection.emote = dizzy ? "confused" : "relaxed";
    } else {
        switch (context->companion.expression) {
        case APP_COMPANION_EXPRESSION_WAKING:
            selection.recipe = APP_RESPONSE_ACKNOWLEDGE;
            selection.priority = APP_RESPONSE_PRIORITY_TOUCH;
            selection.gesture = APP_RESPONSE_GESTURE_TAIL_WAG;
            selection.clip = APP_EXPRESSION_CLIP_WAKE;
            selection.emote = "happy";
            break;
        case APP_COMPANION_EXPRESSION_CURIOUS:
            selection.recipe = APP_RESPONSE_ATTEND;
            selection.priority = APP_RESPONSE_PRIORITY_POSTURE;
            selection.gesture = APP_RESPONSE_GESTURE_LOOK;
            selection.clip = APP_EXPRESSION_CLIP_LOOK_AROUND;
            selection.emote = "question";
            break;
        case APP_COMPANION_EXPRESSION_WALKING:
            if (now_ms - context->companion.expression_started_ms >=
                app_expression_timeline_duration_ms(APP_EXPRESSION_CLIP_TAIL_WAG)) break;
            selection.recipe = APP_RESPONSE_ACKNOWLEDGE;
            selection.priority = APP_RESPONSE_PRIORITY_WALKING;
            selection.gesture = APP_RESPONSE_GESTURE_TAIL_WAG;
            selection.clip = APP_EXPRESSION_CLIP_TAIL_WAG;
            selection.emote = "relaxed";
            break;
        case APP_COMPANION_EXPRESSION_STARTLED:
            selection.recipe = APP_RESPONSE_SAFETY;
            selection.priority = APP_RESPONSE_PRIORITY_SAFETY;
            selection.emote = "shocked";
            break;
        case APP_COMPANION_EXPRESSION_DOCKED:
        case APP_COMPANION_EXPRESSION_SLEEPING:
        default:
            break;
        }
    }
    return selection;
}

static selection_t transient_selection(const app_response_event_t *event, uint8_t variant)
{
    selection_t selection = {
        .recipe = APP_RESPONSE_QUIET, .priority = APP_RESPONSE_PRIORITY_QUIET,
        .gesture = APP_RESPONSE_GESTURE_NONE, .clip = APP_EXPRESSION_CLIP_QUIET,
        .emote = "idle", .sequence = event->sequence,
    };
    switch (event->kind) {
    case APP_RESPONSE_EVENT_PREVIEW:
        selection.recipe = APP_RESPONSE_PREVIEW;
        selection.priority = APP_RESPONSE_PRIORITY_PREVIEW;
        selection.emote = event->emote;
        selection.duration_ms = APP_RESPONSE_PREVIEW_MS;
        selection.listening = event->listening;
        break;
    case APP_RESPONSE_EVENT_TOUCH:
        selection.recipe = APP_RESPONSE_ACKNOWLEDGE;
        selection.priority = APP_RESPONSE_PRIORITY_TOUCH;
        selection.emote = variant == 2U ? "loving" : "happy";
        selection.duration_ms = variant == 0U ?
            app_expression_timeline_duration_ms(APP_EXPRESSION_CLIP_TAIL_WAG) : 2800U;
        if (variant == 0U) {
            selection.gesture = APP_RESPONSE_GESTURE_TAIL_WAG;
            selection.clip = APP_EXPRESSION_CLIP_TAIL_WAG;
        }
        break;
    case APP_RESPONSE_EVENT_TILT:
        selection.recipe = APP_RESPONSE_ATTEND;
        selection.priority = APP_RESPONSE_PRIORITY_POSTURE;
        if (variant == 0U) {
            selection.emote = "confused";
            selection.duration_ms = 2600U;
        } else {
            selection.emote = "question";
            selection.duration_ms = 2600U;
            if (variant == 1U) {
                selection.gesture = APP_RESPONSE_GESTURE_LOOK;
                selection.clip = APP_EXPRESSION_CLIP_LOOK_AROUND;
                selection.duration_ms = app_expression_timeline_duration_ms(selection.clip);
            }
        }
        break;
    case APP_RESPONSE_EVENT_PERFORM_LOOK:
    case APP_RESPONSE_EVENT_PERFORM_SWAY:
    case APP_RESPONSE_EVENT_PERFORM_BUBBLE:
    case APP_RESPONSE_EVENT_PERFORM_PEEK:
    case APP_RESPONSE_EVENT_IDLE_LOOK:
        selection.recipe = APP_RESPONSE_IDLE_LOOK;
        selection.priority = APP_RESPONSE_PRIORITY_IDLE;
        selection.emote = valid_emote(event->emote) ? event->emote : "look_around";
        if (strcmp(selection.emote, "relaxed") == 0 ||
            strcmp(selection.emote, "winking") == 0) {
            selection.duration_ms = strcmp(selection.emote, "relaxed") == 0 ? 3200U : 2600U;
        } else {
            selection.gesture = APP_RESPONSE_GESTURE_LOOK;
            selection.clip = APP_EXPRESSION_CLIP_IDLE_LOOK;
        }
        if (strcmp(selection.emote, "beat_swing") == 0) {
            selection.gesture = APP_RESPONSE_GESTURE_TAIL_WAG;
            selection.clip = APP_EXPRESSION_CLIP_IDLE_SWAY;
        }
        if (event->kind!=APP_RESPONSE_EVENT_IDLE_LOOK) {
            selection.priority=APP_RESPONSE_PRIORITY_PREVIEW;
            selection.emote=event->kind==APP_RESPONSE_EVENT_PERFORM_LOOK ? "look_left" : "beat_swing";
            selection.gesture=event->kind==APP_RESPONSE_EVENT_PERFORM_LOOK ? APP_RESPONSE_GESTURE_LOOK : APP_RESPONSE_GESTURE_TAIL_WAG;
            selection.clip=event->kind==APP_RESPONSE_EVENT_PERFORM_LOOK ? APP_EXPRESSION_CLIP_IDLE_LOOK : APP_EXPRESSION_CLIP_IDLE_SWAY;
        }
        if (selection.gesture != APP_RESPONSE_GESTURE_NONE)
            selection.duration_ms = app_expression_timeline_duration_ms(selection.clip);
        if(event->kind!=APP_RESPONSE_EVENT_IDLE_LOOK) {
            if(event->kind==APP_RESPONSE_EVENT_PERFORM_BUBBLE)selection.emote="surprised";
            if(event->kind==APP_RESPONSE_EVENT_PERFORM_PEEK)selection.emote="angry";
        }
        break;
    case APP_RESPONSE_EVENT_SPOTTED:
        selection.recipe = APP_RESPONSE_SPOTTED;
        selection.priority = APP_RESPONSE_PRIORITY_TOUCH;
        selection.emote = "surprised";
        selection.duration_ms = 2200U;
        break;
    default: break;
    }
    return selection;
}

/* Only the quiet response owns natural blinking; higher priorities reset its wait.
 * A deterministic cadence keeps playback reproducible and allocates no resources. */
static void select_quiet_blink(app_response_t *owner, selection_t *selected, uint32_t now_ms)
{
    static const uint32_t intervals_ms[] = {3600U, 4800U, 3200U, 5200U};
    if (selected->recipe != APP_RESPONSE_QUIET) {
        owner->quiet_active = false;
        return;
    }
    if (!owner->quiet_active) {
        owner->quiet_started_ms = now_ms;
        owner->quiet_active = true;
    } else if (now_ms - owner->quiet_started_ms >= intervals_ms[owner->quiet_interval]) {
        owner->quiet_started_ms = now_ms;
        owner->quiet_interval = (uint8_t)((owner->quiet_interval + 1U) %
            (sizeof(intervals_ms) / sizeof(intervals_ms[0])));
        ++owner->quiet_sequence;
    }
    selected->sequence = owner->quiet_sequence;
}

bool app_response_init(app_response_t *owner)
{
    if (!owner) return false;
    memset(owner, 0, sizeof(*owner));
    owner->current.contract_version = APP_RESPONSE_CONTRACT_VERSION;
    return app_expression_timeline_init(&owner->timeline) == APP_EXPRESSION_TIMELINE_OK;
}

bool app_response_enable_variation(app_response_t *owner, uint32_t seed)
{
    if (!owner || owner->initialized || owner->variation_enabled) return false;
    owner->variation_seed = seed ? seed : UINT32_C(0x9e3779b9);
    owner->variation_enabled = true;
    return true;
}

/* Choose once on a new response, never on a frame. The response remains the
 * sole timeline owner; visual phases do not change revision or body leases. */
static void choose_body_participation(app_response_t *owner,
    const app_response_context_t *context, uint32_t now_ms)
{
    app_response_snapshot_t *s = &owner->current;
    s->body_enabled = true;
    if(context->body_busy || (owner->transient_active && owner->transient.suppress_body)) {
        s->body_enabled=false;return;
    }
    if (context->voice==APP_RESPONSE_VOICE_REPLY) {
        s->body_enabled=false;
        if (!context->body_session_enabled || !context->audible || !s->duration_ms ||
            s->gesture==APP_RESPONSE_GESTURE_NONE || !owner->variation_enabled) return;
        uint32_t chance=owner->variation_seed ^ context->voice_generation ^
            (context->emotion_sequence*UINT32_C(0x9e3779b9));
        chance^=chance>>16; chance*=UINT32_C(0x7feb352d); chance^=chance>>15;
        if (chance%3U==0U || (owner->have_body && now_ms-owner->last_body_at_ms <
            owner->last_body_duration_ms+5000U)) return;
        if (owner->body_streak>=2U) { owner->body_streak=0U; return; }
        s->body_enabled=true;
        owner->last_body_at_ms=now_ms;
        owner->last_body_duration_ms=s->duration_ms;
        owner->have_body=true;
        ++owner->body_streak;
        return;
    }
    if (owner->transient_active && (owner->transient.kind==APP_RESPONSE_EVENT_PERFORM_LOOK ||
        owner->transient.kind==APP_RESPONSE_EVENT_PERFORM_SWAY ||
        owner->transient.kind==APP_RESPONSE_EVENT_PERFORM_BUBBLE ||
        owner->transient.kind==APP_RESPONSE_EVENT_PERFORM_PEEK)) return;
    if (!owner->variation_enabled) return;
    s->body_enabled = false;
    const bool candidate = s->duration_ms &&
        (s->gesture == APP_RESPONSE_GESTURE_LOOK || s->gesture == APP_RESPONSE_GESTURE_TAIL_WAG) &&
        (s->recipe == APP_RESPONSE_IDLE_LOOK || s->recipe == APP_RESPONSE_ACKNOWLEDGE ||
         s->recipe == APP_RESPONSE_ATTEND);
    if (!candidate || context->voice != APP_RESPONSE_VOICE_NONE ||
        context->companion.mode != APP_COMPANION_MODE_TETHERED ||
        !context->companion.motion_allowed || context->companion.safety_blocked ||
        context->companion.estop_latched || context->companion.sensor_stale) {
        if (s->recipe == APP_RESPONSE_IDLE_LOOK) owner->body_streak = 0;
        return;
    }
    const uint32_t age = now_ms - owner->last_body_at_ms;
    if (owner->have_body && (age >= UINT32_C(0x80000000) ||
        age < owner->last_body_duration_ms + APP_RESPONSE_BODY_REST_MS)) return;
    if (owner->body_streak >= 2U) {
        owner->body_streak = 0;
        return;
    }
    s->body_enabled = true;
    owner->last_body_at_ms = now_ms;
    owner->last_body_duration_ms = s->duration_ms;
    owner->have_body = true;
    ++owner->body_streak;
}

static void update_face_cue(app_response_t *owner, uint32_t now_ms)
{
    app_response_snapshot_t *s = &owner->current;
    const uint32_t elapsed = now_ms - s->started_at_ms;
    const char *face = s->emote;
    uint8_t cue = 0;
    if (owner->variation_enabled && s->recipe == APP_RESPONSE_IDLE_LOOK &&
        s->expression.clip == APP_EXPRESSION_CLIP_IDLE_LOOK) {
        const bool left = strcmp(s->emote, "look_left") == 0;
        face = left ? "look_left" : "look_right";
        if (elapsed >= 7100U) { face = "relaxed"; cue = 3; }
        else if (elapsed >= 4400U) { face = left ? "look_right" : "look_left"; cue = 2; }
        else if (elapsed >= 2600U) { face = "question"; cue = 1; }
    } else if (owner->variation_enabled && s->recipe == APP_RESPONSE_IDLE_LOOK &&
        s->expression.clip == APP_EXPRESSION_CLIP_IDLE_SWAY) {
        if (elapsed >= 9600U) { face = "relaxed"; cue = 4; }
        else if (elapsed >= 8100U) { face = "funny"; cue = 3; }
        else if (elapsed >= 5400U) { face = "beat_swing"; cue = 2; }
        else if (elapsed >= 2700U) { face = "happy"; cue = 1; }
    } else if (owner->variation_enabled && s->recipe == APP_RESPONSE_SPOTTED && elapsed >= 1100U) {
        face = owner->transient_variant == 2U ? "winking" : "happy";
        cue = 1;
    } else if (owner->variation_enabled && s->duration_ms &&
        (s->recipe == APP_RESPONSE_ACKNOWLEDGE || s->recipe == APP_RESPONSE_ATTEND) &&
        elapsed < s->duration_ms && s->duration_ms - elapsed <= 600U) {
        face = "relaxed";
        cue = 1;
    }
    memset(s->face_emote, 0, sizeof(s->face_emote));
    memcpy(s->face_emote, face, strlen(face));
    s->face_cue = cue;
}

void app_response_cancel_idle(app_response_t *owner)
{
    if (owner && owner->transient_active && owner->transient.kind == APP_RESPONSE_EVENT_IDLE_LOOK)
        owner->transient_active = false;
}

void app_response_cancel_performance(app_response_t *owner)
{
    if (owner && owner->transient_active && (owner->transient.kind==APP_RESPONSE_EVENT_PREVIEW ||
        owner->transient.kind==APP_RESPONSE_EVENT_PERFORM_LOOK || owner->transient.kind==APP_RESPONSE_EVENT_PERFORM_SWAY ||
        owner->transient.kind==APP_RESPONSE_EVENT_PERFORM_BUBBLE || owner->transient.kind==APP_RESPONSE_EVENT_PERFORM_PEEK))
        owner->transient_active=false;
}

static app_response_event_result_t accept_event(app_response_t *owner,
    const app_response_context_t *context, const app_response_event_t *event,
    const selection_t *base, uint32_t now_ms)
{
    if (!event) return APP_RESPONSE_NO_EVENT;
    if (event->kind < APP_RESPONSE_EVENT_PREVIEW || event->kind >= APP_RESPONSE_EVENT_COUNT ||
        (event->kind == APP_RESPONSE_EVENT_PREVIEW && !valid_emote(event->emote)))
        return APP_RESPONSE_INVALID_EVENT;
    if (now_ms - event->occurred_at_ms > APP_RESPONSE_EVENT_MAX_AGE_MS)
        return APP_RESPONSE_STALE;
    if (event->action_epoch != context->companion.action_epoch ||
        event->voice_generation != context->voice_generation)
        return APP_RESPONSE_WRONG_SCOPE;
    const uint32_t distance = event->sequence - owner->last_sequence;
    if (owner->have_sequence && (distance == 0U || distance >= UINT32_C(0x80000000)))
        return APP_RESPONSE_DUPLICATE;
    /* A rejected low-priority event is consumed, never replayed after the dialog. */
    owner->have_sequence = true;
    owner->last_sequence = event->sequence;
    if (event->kind != APP_RESPONSE_EVENT_CANCEL) {
        const uint8_t variant = owner->variation_enabled ?
            (uint8_t)((variation_key(event) ^ owner->variation_seed) % 3U) :
            (event->kind == APP_RESPONSE_EVENT_TILT ? 1U : 0U);
        const selection_t requested = transient_selection(event, variant);
        const selection_t active = owner->transient_active
            ? transient_selection(&owner->transient, owner->transient_variant) : *base;
        if (requested.priority < base->priority || requested.priority < active.priority)
            return APP_RESPONSE_BUSY;
        if (owner->cooldown_valid[event->kind] &&
            now_ms - owner->cooldown_at[event->kind] < cooldown_ms(event->kind))
            return APP_RESPONSE_COOLDOWN;
        owner->cooldown_valid[event->kind] = true;
        owner->cooldown_at[event->kind] = now_ms;
        owner->transient = *event;
        owner->transient.occurred_at_ms = now_ms;
        owner->transient_variant = variant;
        owner->transient_active = true;
    } else {
        owner->transient_active = false;
        owner->voice_blocked = true;
        owner->blocked_generation = context->voice_generation;
    }
    return APP_RESPONSE_ACCEPTED;
}

bool app_response_update(app_response_t *owner, const app_response_context_t *context,
    const app_response_event_t *event, uint32_t now_ms, app_response_snapshot_t *out)
{
    if (!owner || !context || !out || context->voice < APP_RESPONSE_VOICE_NONE ||
        context->voice > APP_RESPONSE_VOICE_REPLY) return false;
    if (owner->voice_blocked && owner->blocked_generation != context->voice_generation)
        owner->voice_blocked = false;
    if (!context->home && context->voice != APP_RESPONSE_VOICE_NONE) {
        owner->voice_blocked = true;
        owner->blocked_generation = context->voice_generation;
    }
    const selection_t base = base_selection(owner, context, now_ms);
    if(context->completed_body_revision==owner->current.revision && owner->current.body_enabled &&
        owner->current.recipe==APP_RESPONSE_IDLE_LOOK && owner->have_body)
        owner->last_body_duration_ms=now_ms-owner->last_body_at_ms;
    if (owner->transient_active) {
        const selection_t transient = transient_selection(&owner->transient,
            owner->transient_variant);
        if (owner->transient.action_epoch != context->companion.action_epoch ||
            owner->transient.voice_generation != context->voice_generation ||
            now_ms - owner->transient.occurred_at_ms >= transient.duration_ms ||
            base.priority > transient.priority)
            owner->transient_active = false;
    }
    const app_response_event_result_t event_result =
        accept_event(owner, context, event, &base, now_ms);
    selection_t selected = base_selection(owner, context, now_ms);
    if (owner->transient_active) selected = transient_selection(&owner->transient,
        owner->transient_variant);
    select_quiet_blink(owner, &selected, now_ms);
    const bool changed = !owner->initialized || owner->current.recipe != selected.recipe ||
        owner->current.listening != selected.listening ||
        owner->current.gesture != selected.gesture ||
        strcmp(owner->current.emote, selected.emote) != 0 ||
        owner->current.action_epoch != context->companion.action_epoch ||
        owner->current.voice_generation != context->voice_generation ||
        owner->selection_sequence != selected.sequence;
    if (changed) {
        if (app_expression_timeline_start(&owner->timeline, selected.clip, now_ms,
            context->companion.action_epoch) != APP_EXPRESSION_TIMELINE_OK) return false;
        owner->initialized = true;
        owner->selection_sequence = selected.sequence;
        ++owner->current.revision;
        owner->current.started_at_ms = now_ms;
        owner->current.recipe = selected.recipe;
        owner->current.priority = selected.priority;
        owner->current.gesture = selected.gesture;
        owner->current.listening = selected.listening;
        owner->current.duration_ms = selected.duration_ms;
        owner->current.action_epoch = context->companion.action_epoch;
        owner->current.voice_generation = context->voice_generation;
        memset(owner->current.emote, 0, sizeof(owner->current.emote));
        memcpy(owner->current.emote, selected.emote, strlen(selected.emote));
        choose_body_participation(owner, context, now_ms);
    }
    owner->current.visible = context->home;
    owner->current.event_result = event_result;
    if (app_expression_timeline_sample(&owner->timeline, now_ms,
        context->companion.action_epoch, &owner->current.expression) != APP_EXPRESSION_TIMELINE_OK)
        return false;
    update_face_cue(owner, now_ms);
    *out = owner->current;
    return true;
}

bool app_response_read_motion(const app_response_t *owner,
    const app_response_snapshot_t *snapshot, const app_companion_state_snapshot_t *companion,
    uint32_t now_ms, app_expression_motion_intent_t *out)
{
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    if (!owner || !snapshot || !companion || !snapshot->visible ||
        !owner->current.body_enabled || !snapshot->body_enabled ||
        snapshot->revision != owner->current.revision ||
        snapshot->recipe != owner->current.recipe ||
        snapshot->gesture == APP_RESPONSE_GESTURE_NONE ||
        (snapshot->gesture == APP_RESPONSE_GESTURE_SETTLE &&
         snapshot->expression.clip != APP_EXPRESSION_CLIP_SOFT_SETTLE) ||
        snapshot->duration_ms == 0U ||
        now_ms - snapshot->started_at_ms >= snapshot->duration_ms)
        return false;
    if (!app_expression_timeline_read_motion(&owner->timeline, &snapshot->expression,
        companion, now_ms, out)) return false;
    if (snapshot->recipe == APP_RESPONSE_IDLE_LOOK && strcmp(snapshot->emote, "look_left") == 0)
        out->axis[1] = -out->axis[1]; /* Timeline order: lift, yaw, thrust. */
    return true;
}

const char *app_response_recipe_name(app_response_recipe_t recipe)
{
    static const char *const names[] = {
        "quiet", "idle_look", "attend", "acknowledge", "preview", "preparing",
        "listening", "thinking", "reply", "user_control", "safety", "hidden", "dizzy", "relieved", "spotted",
    };
    return recipe >= APP_RESPONSE_QUIET && recipe <= APP_RESPONSE_SPOTTED ? names[recipe] : "unknown";
}

const char *app_response_gesture_name(app_response_gesture_t gesture)
{
    static const char *const names[] = {"none", "look", "tail_wag", "sway", "settle"};
    return gesture >= APP_RESPONSE_GESTURE_NONE && gesture <= APP_RESPONSE_GESTURE_SETTLE
        ? names[gesture] : "unknown";
}
