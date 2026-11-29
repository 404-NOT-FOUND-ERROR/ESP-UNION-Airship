// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "app_expression_timeline.h"

#ifdef __cplusplus
extern "C" {
#endif

#define APP_RESPONSE_CONTRACT_VERSION 1U
#define APP_RESPONSE_EMOTE_BYTES 24U
#define APP_RESPONSE_EVENT_MAX_AGE_MS 500U
#define APP_RESPONSE_PREVIEW_MS 30000U
#define APP_RESPONSE_BODY_REST_MS 45000U

typedef enum {
    APP_RESPONSE_VOICE_NONE = 0,
    APP_RESPONSE_VOICE_PREPARING,
    APP_RESPONSE_VOICE_LISTENING,
    APP_RESPONSE_VOICE_THINKING,
    APP_RESPONSE_VOICE_REPLY,
} app_response_voice_t;

typedef enum {
    APP_RESPONSE_QUIET = 0,
    APP_RESPONSE_IDLE_LOOK,
    APP_RESPONSE_ATTEND,
    APP_RESPONSE_ACKNOWLEDGE,
    APP_RESPONSE_PREVIEW,
    APP_RESPONSE_PREPARING,
    APP_RESPONSE_LISTENING,
    APP_RESPONSE_THINKING,
    APP_RESPONSE_REPLY,
    APP_RESPONSE_USER_CONTROL,
    APP_RESPONSE_SAFETY,
    APP_RESPONSE_HIDDEN,
    APP_RESPONSE_DIZZY,
    APP_RESPONSE_RELIEVED,
    APP_RESPONSE_SPOTTED,
} app_response_recipe_t;

typedef enum {
    APP_RESPONSE_COMFORT_NONE, APP_RESPONSE_COMFORT_DIZZY, APP_RESPONSE_COMFORT_RELIEVED,
} app_response_comfort_t;

typedef enum {
    APP_RESPONSE_GESTURE_NONE = 0,
    APP_RESPONSE_GESTURE_LOOK,
    APP_RESPONSE_GESTURE_TAIL_WAG,
    APP_RESPONSE_GESTURE_SWAY,
    APP_RESPONSE_GESTURE_SETTLE,
} app_response_gesture_t;

typedef enum {
    APP_RESPONSE_PRIORITY_QUIET = 0,
    APP_RESPONSE_PRIORITY_IDLE = 10,
    APP_RESPONSE_PRIORITY_WALKING = 20,
    APP_RESPONSE_PRIORITY_POSTURE = 30,
    APP_RESPONSE_PRIORITY_TOUCH = 40,
    APP_RESPONSE_PRIORITY_PREVIEW = 50,
    APP_RESPONSE_PRIORITY_DIALOGUE = 70,
    APP_RESPONSE_PRIORITY_USER = 90,
    APP_RESPONSE_PRIORITY_SAFETY = 100,
    APP_RESPONSE_PRIORITY_HIDDEN = 110,
} app_response_priority_t;

typedef enum {
    APP_RESPONSE_EVENT_PREVIEW = 0,
    APP_RESPONSE_EVENT_TOUCH,
    APP_RESPONSE_EVENT_TILT,
    APP_RESPONSE_EVENT_IDLE_LOOK,
    APP_RESPONSE_EVENT_CANCEL,
    APP_RESPONSE_EVENT_SPOTTED,
    APP_RESPONSE_EVENT_PERFORM_LOOK,
    APP_RESPONSE_EVENT_PERFORM_SWAY,
    APP_RESPONSE_EVENT_PERFORM_BUBBLE,
    APP_RESPONSE_EVENT_PERFORM_PEEK,
    APP_RESPONSE_EVENT_COUNT,
} app_response_event_kind_t;

typedef enum {
    APP_RESPONSE_NO_EVENT = 0,
    APP_RESPONSE_ACCEPTED,
    APP_RESPONSE_DUPLICATE,
    APP_RESPONSE_STALE,
    APP_RESPONSE_WRONG_SCOPE,
    APP_RESPONSE_BUSY,
    APP_RESPONSE_COOLDOWN,
    APP_RESPONSE_INVALID_EVENT,
} app_response_event_result_t;

/** Latest owner-loop observations. emotion is borrowed only during update(). */
typedef struct {
    app_companion_state_snapshot_t companion;
    app_response_voice_t voice;
    app_response_comfort_t comfort;
    uint32_t voice_generation;
    uint32_t emotion_sequence; /**< Played emotion cue ID within this voice generation. */
    const char *emotion; /**< Normalized immutable catalog name, or NULL for neutral. */
    bool audible; /**< True only after local playback in this voice generation. */
    bool home;
    bool user_control;
    bool body_session_enabled; /**< Boot-local permission; separate from motor preparation. */
    bool body_busy; /**< New visual responses remain live; their body candidate is discarded. */
    uint32_t completed_body_revision; /**< Feedback-driven episode finished or withdrew. */
} app_response_context_t;

/** One bounded event. Sequence is a monotonic, owner-wide 32-bit counter. */
typedef struct {
    app_response_event_kind_t kind;
    uint32_t sequence;
    uint32_t occurred_at_ms;
    uint32_t action_epoch;
    uint32_t voice_generation;
    char emote[APP_RESPONSE_EMOTE_BYTES]; /**< PREVIEW catalog token; NUL-terminated. */
    bool listening; /**< PREVIEW only; show the existing listening overlay. */
    bool suppress_body; /**< Candidate was observed while another body episode was running. */
} app_response_event_t;

typedef struct {
    uint32_t contract_version;
    uint32_t revision;
    uint32_t started_at_ms;
    uint32_t duration_ms; /**< Zero for an observed level; otherwise finite. */
    uint32_t action_epoch;
    uint32_t voice_generation;
    app_response_recipe_t recipe;
    app_response_priority_t priority;
    app_response_gesture_t gesture; /**< Semantic intent, never a GPIO/PWM command. */
    app_response_event_result_t event_result;
    char emote[APP_RESPONSE_EMOTE_BYTES];
    char face_emote[APP_RESPONSE_EMOTE_BYTES]; /**< Visual cue; does not restart the body episode. */
    uint8_t face_cue; /**< Phase within this response revision. */
    bool body_enabled; /**< Discretionary decision only; never grants motor ownership. */
    bool listening;
    bool visible;
    app_expression_timeline_snapshot_t expression;
} app_response_snapshot_t;

/** Caller-owned storage. Serialize every call on the single GSP owner loop. */
typedef struct {
    app_expression_timeline_t timeline;
    app_response_snapshot_t current;
    app_response_event_t transient;
    uint32_t last_sequence;
    uint32_t selection_sequence;
    uint32_t blocked_generation;
    uint32_t quiet_started_ms;
    uint32_t quiet_sequence;
    uint32_t variation_seed, last_body_at_ms, last_body_duration_ms;
    uint8_t transient_variant;
    uint8_t body_streak;
    uint8_t quiet_interval;
    bool quiet_active;
    bool variation_enabled, have_body;
    uint32_t cooldown_at[APP_RESPONSE_EVENT_COUNT];
    bool cooldown_valid[APP_RESPONSE_EVENT_COUNT];
    bool initialized;
    bool have_sequence;
    bool transient_active;
    bool voice_blocked;
} app_response_t;

bool app_response_init(app_response_t *owner);
/** Opt in once after init, before the first update. Seed is boot-local. */
bool app_response_enable_variation(app_response_t *owner, uint32_t seed);
/** Withdraw only idle play. Does not block a voice generation or other recipes. */
void app_response_cancel_idle(app_response_t *owner);
/** Withdraw explicit previews only, without blocking a dialogue generation. */
void app_response_cancel_performance(app_response_t *owner);
/** Resolve one context and optional event into a stable, copied response snapshot. */
bool app_response_update(app_response_t *owner, const app_response_context_t *context,
    const app_response_event_t *event, uint32_t now_ms, app_response_snapshot_t *out);
/** Read a fresh body intent; output is zero unless TETHERED and safety permits it. */
bool app_response_read_motion(const app_response_t *owner,
    const app_response_snapshot_t *snapshot, const app_companion_state_snapshot_t *companion,
    uint32_t now_ms, app_expression_motion_intent_t *out);
const char *app_response_recipe_name(app_response_recipe_t recipe);
const char *app_response_gesture_name(app_response_gesture_t gesture);

#ifdef __cplusplus
}
#endif
