// SPDX-License-Identifier: Apache-2.0

#include "app_airboat_ui.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app_airboat_clock.h"
#include "app_companion_state.h"
#include "app_response.h"
#include "app_response_triggers.h"
#include "app_idle_play.h"
#include "app_airboat_response_log.h"
#include "app_expression_view.h"
#include "app_follow_view.h"
#include "app_audio_view.h"
#include "app_connection_view.h"
#include "app_companion_assets.h"
#include "dialogue_layout.h"
#include "ui_navigation.h"
#include "ui_motor_bench.h"
#include "ui_body_control.h"
#include "ui_follow_control.h"
#include "ui_manual_control.h"
#include "ui_remote.h"
#include "ui_peripherals.h"
#include "ui_experience.h"
#include "ui_comfort.h"
#include "ui_presence.h"
#include "ui_device.h"
#include "ui_layout.h"
#include "bundle_gsp.h"
#ifdef ESP_PLATFORM
#include "esp_log.h"
#endif

/* Leave room for a full display pass before the unchanged 150 ms motor lease. */
#define AIRBOAT_TICK_MS 20U
#define TAP_TRAVEL_LIMIT 12

struct app_airboat_ui {
    esp_gsp_handle_t ui;
    app_motor_control_handle_t control;
    app_motor_safety_snapshot_t snapshot;
    app_companion_state_t companion;
    app_response_t response;
    app_response_context_t response_context;
    app_response_snapshot_t response_snapshot;
    app_response_event_t response_event;
    uint32_t response_sequence;
    uint32_t shown_response_revision;
    uint8_t shown_response_face_cue;
    bool response_event_pending;
    app_imu_handle_t imu;
    app_imu_snapshot_t imu_snapshot;
    app_response_posture_t posture;
    app_response_triggers_t triggers;
    app_idle_play_t idle_play;
    uint64_t probe_last_us, probe_started_us, probe_part_us, probe_gap_us, probe_max_us;
    uint64_t probe_window_max_us;
    uint32_t probe_report_ms;
    unsigned probe_stage;
    void *timer;
    void *navigation_timer;
    ui_navigation_t pages;
    bool slider_gesture;
    esp_gsp_err_t last_error;
    app_follow_view_handle_t follow;
    app_expression_view_handle_t face;
    app_audio_view_handle_t audio;
    app_connection_view_handle_t connection;
    app_settings_handle_t settings;
    app_audio_handle_t audio_service;
    app_audio_wake_snapshot_t wake;
    uint32_t wake_starts;
    const char *wake_hint;
    int shown_wake;
    app_settings_snapshot_t settings_snapshot;
    uint8_t shown_volume, shown_brightness;
    const char *settings_hint;
    bool audio_open;
    app_expression_player_snapshot_t face_snapshot;
    app_remote_workbench_t workbench;
    const char *pending_emote;
    bool pending_listen;
    bool home_open;
    const char *face_caption;
    esp_gsp_component_motion_t navigation;
    bool follow_open;
    bool flight_open;
    ui_body_control_t body;
    ui_follow_control_t visual_follow;
    ui_motor_bench_t bench;
    ui_manual_control_t manual;
    ui_remote_t remote;
    ui_peripherals_t peripherals;
    bool home_stop_visible;
    app_remote_performance_snapshot_t performance;
    ui_experience_t experience;
    ui_comfort_t comfort;
    ui_presence_t presence;
    ui_device_t device;
    bool pointer_down;
    bool tap_cancelled;
    int32_t down_x;
    int32_t down_y;
    const char *follow_status;
    app_xiaozhi_handle_t session;
    app_xiaozhi_snapshot_t chat;
    app_xiaozhi_voice_state_t previous_voice;
    bool voice_face;
    const char *music_face;
    bool voice_cancelled;
    app_xiaozhi_dialogue_t dialogue;
    dialogue_layout_t subtitles;
    char shown_lines[2][DIALOGUE_LINE_BYTES];
};

static void update_navigation(struct app_airboat_ui *state);
static void navigate(struct app_airboat_ui *state, airboat_page_t page);

static void pause_wake(struct app_airboat_ui *s)
{
    if (s->audio_service) (void)app_audio_wake_set_window(s->audio_service, false);
}

/* Face tap and local wake deliberately enter the same immediate-capture path. */
static bool begin_conversation(struct app_airboat_ui *s)
{
    if (ui_device_busy(&s->device)) return false;
    pause_wake(s);
    if(!ui_follow_control_enabled(&s->visual_follow))
        ui_presence_poll(&s->presence, false, app_airboat_clock_now_ms());
    if (!s->session || app_xiaozhi_post(s->session, APP_XIAOZHI_VOICE_START) != APP_XIAOZHI_OK)
        return false;
    (void)app_xiaozhi_read(s->session, &s->chat);
    return true;
}

static void refresh_wake(struct app_airboat_ui *s)
{
    if (!s->audio_service || !s->settings || !s->session) return;
    const bool active = s->chat.voice_state >= APP_XIAOZHI_VOICE_PREPARING &&
        s->chat.voice_state <= APP_XIAOZHI_VOICE_DRAINING;
    const bool ready = s->chat.state == APP_XIAOZHI_READY || s->chat.state == APP_XIAOZHI_CHECKED ||
        s->chat.state == APP_XIAOZHI_STANDBY;
    const bool allowed = s->home_open && !s->pages.motion.settling && !active && ready &&
        s->settings_snapshot.wake_enabled && s->settings_snapshot.saved &&
        s->response_snapshot.recipe != APP_RESPONSE_PREVIEW && !s->presence.speaking &&
        !s->presence.pending && !ui_device_busy(&s->device);
    (void)app_audio_wake_set_window(s->audio_service, allowed);
    app_audio_wake_event_t event;
    if (allowed && app_audio_wake_take(s->audio_service, &event) == APP_AUDIO_OK) {
        if (begin_conversation(s)) ++s->wake_starts;
    }
    (void)app_audio_wake_read(s->audio_service, &s->wake);
}

static void remember_error(struct app_airboat_ui *state, esp_gsp_err_t err)
{
    if (err != ESP_GSP_OK) {
        state->last_error = err;
    }
}

static void refresh_settings(struct app_airboat_ui *s)
{
    if (!s->settings || app_settings_read(s->settings, &s->settings_snapshot) != APP_SETTINGS_OK) return;
    const app_settings_snapshot_t *v = &s->settings_snapshot;
    if (s->shown_wake != (int)v->wake_enabled) {
        remember_error(s, gsp_airboat_wake_toggle_text_set_text(s->ui, v->wake_enabled ? "已开启" : "已关闭"));
        remember_error(s, esp_gsp_component_set_color_rgb888(s->ui, GSP_AIRBOAT_OBJ_KEY_WAKE_TOGGLE,
            v->wake_enabled ? 0xFF4C01 : 0x242424));
        s->shown_wake = (int)v->wake_enabled;
    }
    const char *wake_hint = !v->saved ? "保存中" :
        v->wake_enabled ? "回到首页，说出唤醒词" : "点脸也能开始交谈";
    if (s->wake_hint != wake_hint) {
        remember_error(s, gsp_airboat_wake_hint_set_text(s->ui, wake_hint));
        s->wake_hint = wake_hint;
    }
    char text[16];
    if (s->shown_volume != v->volume_percent) {
        snprintf(text, sizeof(text), "%u%%", (unsigned)v->volume_percent);
        remember_error(s, gsp_airboat_volume_value_set_text(s->ui, text));
        remember_error(s, gsp_airboat_volume_slider_set_value(s->ui, v->volume_percent));
        s->shown_volume = v->volume_percent;
    }
    if (s->shown_brightness != v->brightness_percent) {
        snprintf(text, sizeof(text), "%u%%", (unsigned)v->brightness_percent);
        remember_error(s, gsp_airboat_brightness_value_set_text(s->ui, text));
        remember_error(s, gsp_airboat_brightness_slider_set_value(s->ui, v->brightness_percent));
        s->shown_brightness = v->brightness_percent;
    }
    const char *hint = v->error != APP_SETTINGS_OK ? "重新调整" :
        v->pending ? "调整中" : "";
    if (s->settings_hint != hint) {
        remember_error(s, gsp_airboat_settings_hint_set_text(s->ui, hint));
        s->settings_hint = hint;
    }
}

static void queue_response_event(struct app_airboat_ui *state,
    app_response_event_kind_t kind, const char *emote, bool listening, uint32_t now_ms)
{
    /* One local mailbox; an explicit stop wins over a pending decorative response. */
    if (state->response_event_pending && state->response_event.kind == APP_RESPONSE_EVENT_CANCEL)
        return;
    if (app_companion_state_read(&state->companion, &state->response_context.companion) !=
        APP_COMPANION_STATE_OK) {
        remember_error(state, ESP_GSP_ERR_INVALID_STATE);
        return;
    }
    state->response_event = (app_response_event_t) {
        .kind = kind, .sequence = ++state->response_sequence, .occurred_at_ms = now_ms,
        .action_epoch = state->response_context.companion.action_epoch,
        .voice_generation = state->chat.voice_generation, .listening = listening,
        .suppress_body=ui_body_control_performing(&state->body),
    };
    if (emote) snprintf(state->response_event.emote, sizeof(state->response_event.emote), "%s", emote);
    state->response_event_pending = true;
}

static void poll_performance(struct app_airboat_ui *s, uint32_t now)
{
    const app_response_context_t *context=&s->response_context;
    app_peripherals_snapshot_t head={0};
    if (s->peripherals.owner) (void)app_peripherals_read(s->peripherals.owner,&head);
    if (s->snapshot.emergency_stop_latched && (head.servo==APP_SERVO_RUNNING || head.head_pending || head.head_follow)) {
        ui_follow_control_stop(&s->visual_follow);
        app_peripherals_cancel_head(s->peripherals.owner);
    }
    s->performance.head_available=head.active && head.pca==APP_PERIPHERAL_READY &&
        head.servo!=APP_SERVO_FAILED;
    s->performance.head_busy=head.head_pending || head.servo==APP_SERVO_RUNNING;
    s->performance.head_offset=head.head_manual;
    s->performance.follow_phase=(uint8_t)s->visual_follow.phase;
    s->performance.follow_camera=s->body.saved.profile.follow_camera;
    s->performance.follow_head=s->body.saved.profile.follow_head;
    s->performance.follow_issue=(uint8_t)s->visual_follow.issue;
    s->performance.attitude_valid=s->body.snapshot.attitude.valid;
    s->performance.yaw_deg=s->performance.attitude_valid ? s->body.snapshot.attitude.yaw_deg : 0;
    s->performance.altitude_valid=head.valid && head.altitude_valid;
    s->performance.altitude_cm=s->performance.altitude_valid ? head.altitude_cm : 0;
    s->performance.available=s->home_open && !s->pages.motion.settling && !s->pointer_down &&
        context->voice==APP_RESPONSE_VOICE_NONE && !context->user_control &&
        s->comfort.phase==UI_COMFORT_IDLE && !ui_device_busy(&s->device);
    if (s->performance.owned && (!s->home_open || s->pages.motion.settling ||
        s->pointer_down || context->user_control)) {
        if (s->pointer_down) s->tap_cancelled=true;
        app_response_cancel_performance(&s->response);
        ui_body_control_cancel_episode(&s->body); s->performance.owned=false;
    }
    if (s->performance.result==APP_REMOTE_PERFORM_STARTING) {
        if (ui_body_control_actions_active(&s->body)) s->performance.result=APP_REMOTE_PERFORM_OK;
        else if (!ui_body_control_actions_enabled(&s->body)) s->performance.result=APP_REMOTE_PERFORM_POSE;
    }
    if (s->performance.result==APP_REMOTE_PERFORM_HEAD_MOVING) {
        if (head.servo==APP_SERVO_FAILED) s->performance.result=APP_REMOTE_PERFORM_POSE;
        else if (!head.head_pending && head.servo==APP_SERVO_COMPLETE)
            s->performance.result=APP_REMOTE_PERFORM_OK;
    }
    app_remote_performance_request_t request;
    if (!app_remote_take_performance(s->remote.service,&request)) return;
    s->performance.sequence=request.sequence;
    s->performance.result=APP_REMOTE_PERFORM_OK;
    if (request.action==APP_REMOTE_PERFORM_STOP || request.action==APP_REMOTE_PERFORM_CANCEL ||
        request.action==APP_REMOTE_PERFORM_UNFOLLOW) {
        ui_follow_control_stop(&s->visual_follow);
        app_peripherals_cancel_head(s->peripherals.owner);
        app_response_cancel_performance(&s->response);
        ui_body_control_cancel_episode(&s->body);
        if (request.action==APP_REMOTE_PERFORM_STOP || request.action==APP_REMOTE_PERFORM_UNFOLLOW)
            (void)ui_body_control_set_actions(&s->body,false,false);
        s->performance.owned=false;
        s->performance.result=APP_REMOTE_PERFORM_STOPPED;
        return;
    }
    if (now-request.issued_ms>=1000U) { s->performance.result=APP_REMOTE_PERFORM_STALE; return; }
    if (!s->performance.available) { s->performance.result=APP_REMOTE_PERFORM_BUSY; return; }
    if (request.action==APP_REMOTE_PERFORM_CLEAR) {
        (void)app_motor_control_post(s->control,APP_MOTOR_CONTROL_ACTION_CLEAR_ESTOP);
        return;
    }
    if (s->snapshot.emergency_stop_latched) { s->performance.result=APP_REMOTE_PERFORM_POSE; return; }
    if(request.action>=APP_REMOTE_PERFORM_FOLLOW && request.action<=APP_REMOTE_PERFORM_HEAD_UP_NEGATIVE) {
        const int value=request.action==APP_REMOTE_PERFORM_FOLLOW?1:
            request.action==APP_REMOTE_PERFORM_UNFOLLOW?0:(int)request.action-(int)APP_REMOTE_PERFORM_CAMERA_BOW+2;
        const app_voice_device_request_t command={.operation=APP_VOICE_DEVICE_FOLLOW,.value=value};
        const app_voice_device_reply_t reply=ui_follow_control_apply(&s->visual_follow,&command);
        s->performance.result=reply.ok?APP_REMOTE_PERFORM_OK:APP_REMOTE_PERFORM_POSE;
        return;
    }
    if (request.action==APP_REMOTE_PERFORM_HEAD_LEFT ||
        request.action==APP_REMOTE_PERFORM_HEAD_CENTER ||
        request.action==APP_REMOTE_PERFORM_HEAD_RIGHT) {
        ui_follow_control_stop(&s->visual_follow);
        const int degrees=request.action==APP_REMOTE_PERFORM_HEAD_LEFT ? -15 :
            request.action==APP_REMOTE_PERFORM_HEAD_RIGHT ? 15 : 0;
        app_response_cancel_performance(&s->response);
        ui_body_control_cancel_episode(&s->body);
        if (!s->peripherals.owner || !app_peripherals_request_head(s->peripherals.owner,degrees)) {
            s->performance.result=APP_REMOTE_PERFORM_POSE;
            return;
        }
        s->performance.result=APP_REMOTE_PERFORM_HEAD_MOVING;
        s->performance.owned=false;
        return;
    }
    if (request.action==APP_REMOTE_PERFORM_PREPARE) {
        ui_follow_control_stop(&s->visual_follow);
        if (!s->body.saved.saved || !app_motion_profile_ready(&s->body.saved.profile))
            s->performance.result=APP_REMOTE_PERFORM_INSTALL;
        else if (!ui_body_control_set_actions(&s->body,true,true))
            s->performance.result=APP_REMOTE_PERFORM_POSE;
        else if (!ui_body_control_actions_active(&s->body))
            s->performance.result=APP_REMOTE_PERFORM_STARTING;
        return;
    }
    if (request.action==APP_REMOTE_PERFORM_FACE) {
        const app_companion_emote_t *emote=app_companion_assets_find(request.emote);
        if (!emote) { s->performance.result=APP_REMOTE_PERFORM_BUSY; return; }
        app_response_cancel_performance(&s->response);
        queue_response_event(s,APP_RESPONSE_EVENT_PREVIEW,emote->name,false,now);
    } else {
        if (!ui_body_control_actions_active(&s->body)) { s->performance.result=APP_REMOTE_PERFORM_NEEDS_PREPARE; return; }
        app_response_cancel_performance(&s->response);
        const app_response_event_kind_t event=request.action==APP_REMOTE_PERFORM_LOOK?
            APP_RESPONSE_EVENT_PERFORM_LOOK:request.action==APP_REMOTE_PERFORM_BUBBLE?
            APP_RESPONSE_EVENT_PERFORM_BUBBLE:request.action==APP_REMOTE_PERFORM_PEEK?
            APP_RESPONSE_EVENT_PERFORM_PEEK:APP_RESPONSE_EVENT_PERFORM_SWAY;
        queue_response_event(s,event,NULL,false,now);
    }
    s->performance.owned=true;
}

static void refresh_response(struct app_airboat_ui *state, uint32_t now_ms)
{
    ui_body_control_poll(&state->body,&state->companion,now_ms);
    app_response_context_t *context = &state->response_context;
    if (app_companion_state_tick(&state->companion, now_ms) != APP_COMPANION_STATE_OK ||
        app_companion_state_read(&state->companion, &context->companion) != APP_COMPANION_STATE_OK) {
        remember_error(state, ESP_GSP_ERR_INVALID_STATE);
        return;
    }
    context->home = state->home_open;
    context->user_control = state->remote.snapshot.ready || state->remote.snapshot.pending ||
        state->manual.snapshot.mode == APP_MOTOR_CONTROL_MODE_MANUAL ||
        state->manual.snapshot.mode == APP_MOTOR_CONTROL_MODE_BENCH;
    context->body_session_enabled=ui_body_control_actions_enabled(&state->body);
    /* An explicit performance has already claimed this response's body intent.
     * Its spoken confirmation may carry emotions, but must not start a separate
     * automatic score before the requested performance begins. */
    context->body_busy=ui_body_control_performing(&state->body) ||
        (state->device.pending && state->device.operation==APP_VOICE_DEVICE_PERFORM);
    context->completed_body_revision=state->body.completed_body_revision;
    context->comfort = ui_comfort_face(&state->comfort);
    context->voice_generation = state->chat.voice_generation;
    context->voice = APP_RESPONSE_VOICE_NONE;
    switch (state->chat.voice_state) {
    case APP_XIAOZHI_VOICE_PREPARING: context->voice = APP_RESPONSE_VOICE_PREPARING; break;
    case APP_XIAOZHI_VOICE_LISTENING: context->voice = APP_RESPONSE_VOICE_LISTENING; break;
    case APP_XIAOZHI_VOICE_SENDING:
    case APP_XIAOZHI_VOICE_THINKING: context->voice = APP_RESPONSE_VOICE_THINKING; break;
    case APP_XIAOZHI_VOICE_SPEAKING:
    case APP_XIAOZHI_VOICE_DRAINING: context->voice = APP_RESPONSE_VOICE_REPLY; break;
    default: break;
    }
    context->audible = context->voice == APP_RESPONSE_VOICE_REPLY && state->dialogue.speaking &&
        state->dialogue.generation == state->chat.voice_generation;
    const app_companion_emote_t *emote = context->audible
        ? app_companion_assets_find(state->dialogue.emotion) : NULL;
    context->emotion = emote ? emote->name : "neutral";
    context->emotion_sequence = context->audible ? state->dialogue.emotion_sequence : 0U;
    poll_performance(state,now_ms);
    state->posture.valid = false;
    if (state->imu && app_imu_read(state->imu, &state->imu_snapshot) == ESP_OK) {
        const app_imu_snapshot_t *sample = &state->imu_snapshot;
        state->posture.timestamp_us = sample->timestamp_us;
        state->posture.age_ms = sample->age_ms;
        state->posture.valid = sample->valid && sample->state == APP_IMU_RUNNING;
        /* Physical axes confirmed by the recorded six-pose capture. */
        state->posture.accel_g[0] = -sample->accel_g[1];
        state->posture.accel_g[1] = -sample->accel_g[0];
        state->posture.accel_g[2] = -sample->accel_g[2];
        state->posture.gyro_dps[0] = -sample->gyro_dps[1];
        state->posture.gyro_dps[1] = -sample->gyro_dps[0];
        state->posture.gyro_dps[2] = -sample->gyro_dps[2];
    }
    /* Assess freshness after the synchronized read; a new IMU acquisition can
     * otherwise appear a millisecond ahead of the tick's entry timestamp. */
    now_ms = app_airboat_clock_now_ms();
    const bool available = !ui_follow_control_enabled(&state->visual_follow) && context->home && context->voice == APP_RESPONSE_VOICE_NONE &&
        (context->companion.mode == APP_COMPANION_MODE_BERTH ||
         context->companion.mode == APP_COMPANION_MODE_TETHERED) &&
        !context->companion.safety_blocked && !context->companion.startled &&
        !context->user_control && !state->remote.snapshot.ready && !state->remote.snapshot.pending &&
        !ui_device_busy(&state->device) &&
        !state->pointer_down && !state->response_event_pending &&
        state->comfort.phase == UI_COMFORT_IDLE &&
        state->response_snapshot.priority <= APP_RESPONSE_PRIORITY_POSTURE;
    app_response_event_kind_t automatic_event = APP_RESPONSE_EVENT_COUNT;
    const bool playing = state->response_snapshot.recipe == APP_RESPONSE_IDLE_LOOK;
    const bool automatic = app_response_triggers_update(&state->triggers,
        &state->posture, available && !playing, false, now_ms, &automatic_event);
    if (automatic) queue_response_event(state, automatic_event, NULL, false, now_ms);
    /* Raw arrival samples withdraw play before the confirmed greeting edge.
     * Own body motion must not masquerade as a new tilt interaction. */
    const bool observed = state->presence.enabled && state->presence.camera &&
        !state->presence.closing && state->presence.visible != UI_PRESENCE_UNKNOWN;
    const bool arriving = state->presence.pending || state->presence.speaking ||
        (state->presence.armed && state->presence.sample_person);
    const bool idle_allowed = available && !state->pages.motion.settling &&
        !state->snapshot.emergency_stop_latched && observed && !arriving && !automatic &&
        state->posture.valid && state->posture.age_ms <= 200U &&
        (!playing || !state->body.snapshot.prepared ||
            state->body.snapshot.arbitration.state != APP_MOTION_DATA);
    if (!idle_allowed) app_response_cancel_idle(&state->response);
    const bool quiet = state->response_snapshot.recipe == APP_RESPONSE_QUIET;
    /* This gate starts the next wait only. Own commanded rotation must never
     * cancel its running clip merely because it is not yet stationary. */
    const bool settled = app_idle_play_settled(&state->idle_play,
        state->body.snapshot.prepared, idle_allowed && quiet,
        &state->body.snapshot.attitude, app_airboat_clock_now_us());
    const app_idle_play_choice_t choice = app_idle_play_tick(&state->idle_play,
        idle_allowed && settled, quiet, now_ms);
    const char *idle = app_idle_play_emote(choice);
    if(state->response_event_pending && state->device.perform_suppressed &&
        state->response_event.kind>=APP_RESPONSE_EVENT_PERFORM_LOOK &&
        state->response_event.kind<=APP_RESPONSE_EVENT_PERFORM_PEEK) {
        state->response_event.suppress_body=true;
        state->device.perform_suppressed=false;
    }
    if (idle) {
        ++state->triggers.idle_count;
        queue_response_event(state, APP_RESPONSE_EVENT_IDLE_LOOK, idle, false, now_ms);
    }
    if (!app_response_update(&state->response, context,
        state->response_event_pending ? &state->response_event : NULL, now_ms,
        &state->response_snapshot)) {
        remember_error(state, ESP_GSP_ERR_INVALID_STATE);
        return;
    }
    state->response_event_pending = false;
    state->performance.prepared=state->body.snapshot.prepared;
    state->performance.active=state->performance.owned &&
        (ui_body_control_performing(&state->body) ||
         state->response_snapshot.priority==APP_RESPONSE_PRIORITY_PREVIEW);
    if (state->performance.owned && !state->performance.active) state->performance.owned=false;
    app_remote_publish_performance(state->remote.service,&state->performance);
    if(!ui_follow_control_enabled(&state->visual_follow)) ui_body_control_submit(&state->body,&state->response,&state->response_snapshot,
        &context->companion,state->device.music ? &state->device.music_snapshot : NULL,
        state->home_open,!state->pages.motion.settling && state->pages.motion.value==AIRBOAT_PAGE_BODY,
        app_airboat_clock_now_us());
    ui_follow_control_tick(&state->visual_follow,&state->presence,
        state->home_open && !state->pages.motion.settling && !context->user_control &&
        !state->snapshot.emergency_stop_latched && !state->device.music,
        app_airboat_clock_now_us());
    if (automatic || idle) app_airboat_response_log(automatic ? automatic_event :
        APP_RESPONSE_EVENT_IDLE_LOOK, &state->response_snapshot, now_ms);
    const app_response_snapshot_t *response = &state->response_snapshot;
    state->voice_face = response->priority == APP_RESPONSE_PRIORITY_DIALOGUE;
    const uint8_t cue=response->face_cue;
    const char *face=response->face_emote;
    if (response->visible && (response->revision != state->shown_response_revision ||
        cue != state->shown_response_face_cue)) {
        remember_error(state, app_expression_view_play(state->face, face,
            response->listening, now_ms));
        state->shown_response_revision = response->revision;
        state->shown_response_face_cue=cue;
    }
}

static void resume_after_performance(struct app_airboat_ui *state,uint32_t now_ms)
{
    if (!state->device.performing) return;
    const app_response_snapshot_t *response=&state->response_snapshot;
    const bool performance_response=response->priority==APP_RESPONSE_PRIORITY_PREVIEW &&
        response->recipe==APP_RESPONSE_IDLE_LOOK && response->gesture!=APP_RESPONSE_GESTURE_NONE;
    if (performance_response) state->device.perform_seen=true;
    if (state->device.perform_seen && !performance_response) {
        state->device.performing=false;
        state->device.perform_seen=false;
        const bool talking=state->chat.voice_state>=APP_XIAOZHI_VOICE_PREPARING &&
            state->chat.voice_state<=APP_XIAOZHI_VOICE_DRAINING;
        if(!talking)(void)begin_conversation(state);
    } else if (!state->device.perform_seen &&
        (uint32_t)(now_ms-state->device.perform_started_ms)>=3000U) {
        state->device.performing=false;
        (void)begin_conversation(state);
    }
}

static void refresh_ui(struct app_airboat_ui *state)
{
    refresh_settings(state);
    if (app_motor_control_read(state->control, &state->snapshot) != APP_MOTOR_CONTROL_OK) {
        remember_error(state, ESP_GSP_ERR_INVALID_STATE);
        return;
    }


}

/* Timings are collected without logging before the motor heartbeat. */
static void tick_probe(struct app_airboat_ui *s, unsigned stage)
{
    const uint64_t now=app_airboat_clock_now_us();
    const uint64_t elapsed=now-s->probe_part_us;
    if (elapsed>s->probe_max_us) { s->probe_max_us=elapsed; s->probe_stage=stage; }
    s->probe_part_us=now;
}

static void airboat_tick(esp_gsp_handle_t ui, void *ctx)
{
    (void)ui;
    struct app_airboat_ui *state = ctx;
    const uint64_t started=app_airboat_clock_now_us();
    state->probe_gap_us=state->probe_last_us ? started-state->probe_last_us : 0;
    state->probe_last_us=state->probe_started_us=state->probe_part_us=started;
    if (state->probe_gap_us > state->probe_window_max_us)
        state->probe_window_max_us = state->probe_gap_us;
    state->probe_max_us=0; state->probe_stage=0;
    update_navigation(state);
    tick_probe(state,1);
    if (state->session) {
        (void)app_xiaozhi_read(state->session, &state->chat);
        (void)app_xiaozhi_read_dialogue(state->session, &state->dialogue);
        dialogue_layout_update(&state->subtitles,&state->chat,&state->dialogue,app_airboat_clock_now_ms());
        const bool active = state->chat.voice_state >= APP_XIAOZHI_VOICE_PREPARING &&
                            state->chat.voice_state <= APP_XIAOZHI_VOICE_DRAINING;
        if (!state->home_open && active && !state->voice_cancelled) {
            (void)app_xiaozhi_post(state->session, APP_XIAOZHI_VOICE_CANCEL);
            state->voice_cancelled = true;
        } else if (!active) state->voice_cancelled = false;
        state->previous_voice = state->chat.voice_state;
    }
    refresh_settings(state);
    const ui_device_destination_t device_page=ui_device_tick(&state->device,&state->chat,
        state->home_open && !state->pages.motion.settling,app_airboat_clock_now_ms());
    if (device_page==UI_DEVICE_CAMERA) navigate(state,AIRBOAT_PAGE_FOLLOW);
    else if (device_page==UI_DEVICE_HOME) navigate(state,AIRBOAT_PAGE_HOME);
    else if (device_page==UI_DEVICE_LISTEN) (void)begin_conversation(state);
    else if (device_page==UI_DEVICE_PERFORM_LOOK)
        queue_response_event(state,APP_RESPONSE_EVENT_PERFORM_LOOK,NULL,false,app_airboat_clock_now_ms());
    else if (device_page==UI_DEVICE_PERFORM_SWAY)
        queue_response_event(state,APP_RESPONSE_EVENT_PERFORM_SWAY,NULL,false,app_airboat_clock_now_ms());
    else if (device_page==UI_DEVICE_PERFORM_BUBBLE)
        queue_response_event(state,APP_RESPONSE_EVENT_PERFORM_BUBBLE,NULL,false,app_airboat_clock_now_ms());
    else if (device_page==UI_DEVICE_PERFORM_PEEK)
        queue_response_event(state,APP_RESPONSE_EVENT_PERFORM_PEEK,NULL,false,app_airboat_clock_now_ms());
    if (state->session) app_xiaozhi_service_device(state->session,ui_device_apply,&state->device);
    tick_probe(state,2);
    /* Read the current owner even with its page closed; cached page values can
     * otherwise keep idle play suspended after a completed manual session. */
    const bool owner_read = app_motor_control_read_manual(state->control,
        &state->manual.snapshot) == APP_MOTOR_CONTROL_OK;
    const bool manual = !owner_read || state->remote.snapshot.ready || state->remote.snapshot.pending ||
        state->manual.snapshot.mode == APP_MOTOR_CONTROL_MODE_MANUAL ||
        state->manual.snapshot.mode == APP_MOTOR_CONTROL_MODE_BENCH;
    const bool settled_home = state->home_open && !state->pages.motion.settling;
    const bool desktop = settled_home && !manual && !ui_device_busy(&state->device) &&
        !state->snapshot.emergency_stop_latched && !state->snapshot.armed &&
        state->companion.mode == APP_COMPANION_MODE_BERTH &&
        !state->companion.safety_blocked && !state->companion.startled &&
        state->response_snapshot.recipe!=APP_RESPONSE_PREVIEW;
    const bool link = state->session &&
        (state->chat.state==APP_XIAOZHI_CHECKED || state->chat.state==APP_XIAOZHI_STANDBY);
    const bool invitation_available = desktop && link && !state->pointer_down &&
        state->comfort.phase == UI_COMFORT_IDLE && !state->presence.pending && !state->presence.speaking;
    ui_experience_tick(&state->experience,&state->chat,invitation_available,state->home_open,
        manual,app_airboat_clock_now_ms());
    if (state->session) (void)app_xiaozhi_read(state->session,&state->chat);
    const bool voice_active = state->chat.voice_state >= APP_XIAOZHI_VOICE_PREPARING &&
        state->chat.voice_state <= APP_XIAOZHI_VOICE_DRAINING;
    const bool comfort_eligible = desktop && state->experience.scene.view.phase != APP_EXPERIENCE_ACTIVE;
    const bool sense = comfort_eligible && !voice_active &&
        (state->comfort.phase == UI_COMFORT_IDLE || state->comfort.phase == UI_COMFORT_DIZZY);
    const app_imu_shake_t shake = app_imu_read_shake(state->imu, sense);
    if (state->comfort.phase == UI_COMFORT_DIZZY && shake == APP_IMU_SHAKE_SETTLED && link)
        pause_wake(state);
    ui_comfort_tick(&state->comfort, state->session, &state->chat, &state->dialogue,
        comfort_eligible, !state->pointer_down && (state->comfort.phase == UI_COMFORT_IDLE || link),
        shake, app_airboat_clock_now_ms());
    if (state->session) (void)app_xiaozhi_read(state->session,&state->chat);
    const uint32_t now = app_airboat_clock_now_ms();
    tick_probe(state,3);
    bool still = false;
    if (state->imu && app_imu_read(state->imu, &state->imu_snapshot) == ESP_OK) {
        const app_imu_snapshot_t *sample = &state->imu_snapshot;
        float g2 = 0.0f;
        still = sample->valid && sample->age_ms <= 200U && sample->state == APP_IMU_RUNNING;
        for (unsigned i = 0; i < 3; ++i) {
            g2 += sample->accel_g[i] * sample->accel_g[i];
            if (!(sample->gyro_dps[i] >= -18.0f && sample->gyro_dps[i] <= 18.0f)) still = false;
        }
        still = still && g2 >= 0.85f * 0.85f && g2 <= 1.15f * 1.15f;
    }
    const bool body_home = settled_home && state->body.snapshot.prepared && !manual &&
        !ui_device_busy(&state->device) &&
        !state->snapshot.emergency_stop_latched &&
        state->companion.mode == APP_COMPANION_MODE_TETHERED;
    const bool presence_context = (desktop || body_home) && !manual && state->comfort.phase == UI_COMFORT_IDLE &&
        state->experience.scene.view.phase != APP_EXPERIENCE_ACTIVE;
    const bool person_allowed = presence_context && !state->pointer_down;
    ui_presence_voice_tick(&state->presence, state->session, &state->chat, presence_context, now);
    const bool chat_busy = state->chat.voice_state >= APP_XIAOZHI_VOICE_PREPARING &&
        state->chat.voice_state <= APP_XIAOZHI_VOICE_DRAINING;
    ui_presence_poll(&state->presence,
        ui_follow_control_enabled(&state->visual_follow) ||
        (person_allowed && (still || body_home) && !chat_busy && !state->presence.speaking), now);
    tick_probe(state,4);
    if (!ui_follow_control_enabled(&state->visual_follow) && person_allowed && !chat_busy && ui_presence_spotted(&state->presence, now))
        queue_response_event(state, APP_RESPONSE_EVENT_SPOTTED, NULL, false, now);
    if (ui_presence_voice_due(&state->presence, person_allowed && still && link && !chat_busy, now)) {
        pause_wake(state);
        uint32_t generation = 0;
        if (app_xiaozhi_prompt(state->session, ui_presence_prompt(), &generation) == APP_XIAOZHI_OK)
            ui_presence_voice_started(&state->presence, generation, now);
        if (state->session) (void)app_xiaozhi_read(state->session, &state->chat);
    }
    refresh_wake(state);
    tick_probe(state,5);
    refresh_response(state, app_airboat_clock_now_ms());
    resume_after_performance(state,app_airboat_clock_now_ms());
    tick_probe(state,6);
    if (state->device.music && state->device.music_snapshot.local_music &&
        state->device.music_snapshot.state==APP_AUDIO_PLAYING) {
        const char *emote=ui_body_control_music_emote(state->device.music_snapshot.music_id,
            state->device.music_snapshot.progress_ms);
        if (!state->music_face || strcmp(state->music_face,emote)) {
            remember_error(state,app_expression_view_play(state->face,emote,false,app_airboat_clock_now_ms()));
            state->music_face=emote;
        }
    } else if (state->music_face) {
        remember_error(state,app_expression_view_play(state->face,state->response_snapshot.face_emote,
            state->response_snapshot.listening,app_airboat_clock_now_ms()));
        state->music_face=NULL;
    }
    if (!state->home_open || !state->subtitles.visible) {
        state->subtitles.visible=false;
        state->subtitles.line[0][0]=state->subtitles.line[1][0]='\0';
    }
    if (strcmp(state->shown_lines[0],state->subtitles.line[0])!=0) {
        remember_error(state,gsp_airboat_dialogue_line_0_set_text(state->ui,state->subtitles.line[0]));
        memcpy(state->shown_lines[0],state->subtitles.line[0],DIALOGUE_LINE_BYTES);
    }
    if (strcmp(state->shown_lines[1],state->subtitles.line[1])!=0) {
        remember_error(state,gsp_airboat_dialogue_line_1_set_text(state->ui,state->subtitles.line[1]));
        memcpy(state->shown_lines[1],state->subtitles.line[1],DIALOGUE_LINE_BYTES);
    }
    remember_error(state, app_expression_view_tick(state->face, app_airboat_clock_now_ms()));
    app_expression_view_read(state->face, &state->face_snapshot);
    app_remote_workbench_t *workbench = &state->workbench;
    const app_expression_player_snapshot_t *face = &state->face_snapshot;
    const app_companion_emote_t *emote = app_companion_assets_find(face->emote);
    workbench->catalog = app_companion_catalog_sha256();
    workbench->semantic = face->emote;
    workbench->generation = face->generation;
    workbench->frame = face->frame;
    workbench->frames = face->frames;
    workbench->listen_frame = face->listen_frame;
    workbench->fps = emote && emote->period_ms ? 1000U / emote->period_ms : 25U;
    workbench->active = face->active && !face->failed && state->home_open;
    workbench->playing = face->playing;
    workbench->loop = emote && emote->loop;
    workbench->listening = face->listening;
    /* The shipped Square Pop pack uses complete, unmirrored face frames. */
    workbench->mirror = false;
    if (workbench->turn != state->dialogue.generation || workbench->revision != state->dialogue.revision) {
        workbench->turn = state->dialogue.generation;
        workbench->revision = state->dialogue.revision;
        memcpy(workbench->input, state->dialogue.user, sizeof(workbench->input));
        memcpy(workbench->output, state->dialogue.assistant, sizeof(workbench->output));
    }
    const char *voice_phase = "idle";
    switch (state->chat.voice_state) {
    case APP_XIAOZHI_VOICE_LISTENING: voice_phase = "listening"; break;
    case APP_XIAOZHI_VOICE_SENDING:
    case APP_XIAOZHI_VOICE_THINKING: voice_phase = "thinking"; break;
    case APP_XIAOZHI_VOICE_SPEAKING:
    case APP_XIAOZHI_VOICE_DRAINING: voice_phase = "speaking"; break;
    default: break;
    }
    strcpy(workbench->phase, voice_phase);
    app_remote_publish_workbench(state->remote.service, workbench);
    /* Idle expressions speak for themselves; show only active conversation state. */
    const char *caption = "";
    if(state->body.choreography.view.state==APP_BODY_ACT_TIMEOUT)caption="动作未到位 · 点一下继续";
    if (state->device.music) caption="音乐播放中 · 点一下停止";
    else if(ui_follow_control_enabled(&state->visual_follow) || state->visual_follow.phase==UI_FOLLOW_FAILED)
        caption=ui_follow_control_status(&state->visual_follow);
    switch (state->chat.voice_state) {
    case APP_XIAOZHI_VOICE_PREPARING: caption="正在连接"; break;
    case APP_XIAOZHI_VOICE_LISTENING: caption="聆听"; break;
    case APP_XIAOZHI_VOICE_SENDING:
    case APP_XIAOZHI_VOICE_THINKING: caption="思考"; break;
    case APP_XIAOZHI_VOICE_FAILED:
        caption=(state->chat.state==APP_XIAOZHI_OFFLINE ||
            state->chat.state==APP_XIAOZHI_REGISTERING ||
            state->chat.state==APP_XIAOZHI_CONNECTING ||
            state->chat.state==APP_XIAOZHI_CHECKING ||
            state->chat.state==APP_XIAOZHI_RETRY) ? "正在重连" : "点一下，再试一次";
        break;
    default: break;
    }
    if (state->chat.voice_state >= APP_XIAOZHI_VOICE_PREPARING &&
        state->chat.voice_state <= APP_XIAOZHI_VOICE_DRAINING &&
        state->chat.photo_generation == state->chat.voice_generation) {
        static const char *const countdown[] = {"正在取景", "1", "2", "3"};
        switch (state->chat.photo_state) {
        case APP_XIAOZHI_PHOTO_COUNTDOWN:
            caption = countdown[state->chat.photo_seconds <= 3 ? state->chat.photo_seconds : 0];
            break;
        case APP_XIAOZHI_PHOTO_SAVING: caption = countdown[0]; break;
        case APP_XIAOZHI_PHOTO_CAPTURING:
        case APP_XIAOZHI_PHOTO_EXPLAINING: caption = "正在看清"; break;
        default: break;
        }
    }
    if (state->face_caption != caption) {
        remember_error(state, gsp_airboat_face_caption_set_text(state->ui, caption));
        state->face_caption = caption;
    }
    app_follow_view_tick(state->follow);
    remember_error(state, app_audio_view_tick(state->audio));
    remember_error(state, ui_motor_bench_tick(&state->bench));
    remember_error(state, ui_manual_control_tick(&state->manual));
    remember_error(state, ui_remote_tick(&state->remote));
    remember_error(state, ui_peripherals_tick(&state->peripherals, app_airboat_clock_now_ms()));
    /* This component combines phone and body ownership. Do not enqueue the
     * same visibility every tick: GSP invalidates even unchanged values. */
    const bool home_stop = state->home_open &&
        (state->remote.snapshot.open || state->body.snapshot.prepared);
    if (home_stop != state->home_stop_visible) {
        const esp_gsp_err_t error = gsp_airboat_home_remote_stop_set_visible(state->ui, home_stop);
        remember_error(state, error);
        if (error == ESP_GSP_OK) state->home_stop_visible = home_stop;
    }
    remember_error(state,ui_body_control_tick(&state->body,
        state->pages.motion.value==AIRBOAT_PAGE_BODY && !state->pages.motion.settling,
        state->pages.motion.value==AIRBOAT_PAGE_MOTION_PROFILE && !state->pages.motion.settling));
    remember_error(state, app_connection_view_tick(state->connection,
        state->navigation.value==AIRBOAT_PAGE_CONNECTION &&
        !state->navigation.dragging && !state->navigation.settling));
    const char *status = app_follow_view_status(state->follow);
    if (state->follow_status == NULL || strcmp(state->follow_status, status) != 0) {
        remember_error(state, gsp_airboat_follow_status_set_text(state->ui, status));
        state->follow_status = status;
    }
    refresh_ui(state);
    tick_probe(state,7);
#ifdef ESP_PLATFORM
    if (state->probe_gap_us>120000U || state->probe_max_us>80000U) {
        ESP_LOGW("airboat_tick","slow: gap_us=%lu stage=%u part_us=%lu total_us=%lu prepared=%u",
            (unsigned long)state->probe_gap_us,state->probe_stage,(unsigned long)state->probe_max_us,
            (unsigned long)(app_airboat_clock_now_us()-started),state->body.snapshot.prepared);
    }
    if (now-state->probe_report_ms>=10000U) {
        state->probe_report_ms=now;
        ESP_LOGI("airboat_tick","idle: home=%u prepared=%u presence=%u enabled=%u camera=%u closing=%u frame=%lu voice=%u tick_max_us=%lu",
            state->home_open,state->body.snapshot.prepared,(unsigned)state->presence.visible,
            state->presence.enabled,state->presence.camera!=NULL,state->presence.closing,
            (unsigned long)state->presence.frame.latest.sequence,(unsigned)state->chat.voice_state,
            (unsigned long)state->probe_window_max_us);
        state->probe_window_max_us = 0;
    }
#endif
}

static void update_navigation(struct app_airboat_ui *state)
{
    state->navigation = state->pages.motion;
    const bool home = state->navigation.value == AIRBOAT_PAGE_HOME &&
        !state->navigation.dragging && !state->navigation.settling;
    if (home != state->home_open) {
        remember_error(state, app_expression_view_set_home(state->face, home, app_airboat_clock_now_ms()));
        state->home_open = home;
        state->tap_cancelled = true;
    }
    if (home && state->pending_emote != NULL) {
        queue_response_event(state, APP_RESPONSE_EVENT_PREVIEW, state->pending_emote,
            state->pending_listen, app_airboat_clock_now_ms());
        state->pending_emote = NULL;
    }
    const bool stable = !state->navigation.settling;
    if (stable && !home) remember_error(state, app_expression_view_release_canvas(state->face));
    const bool follow = stable && state->navigation.value == AIRBOAT_PAGE_FOLLOW;
    const bool flight = stable && state->navigation.value == AIRBOAT_PAGE_FLIGHT;
    const bool audio = stable && state->navigation.value == AIRBOAT_PAGE_AUDIO;
    ui_peripherals_open(&state->peripherals,
        stable && state->navigation.value == AIRBOAT_PAGE_PERIPHERALS);
    remember_error(state, ui_motor_bench_open(&state->bench,
        stable && state->navigation.value == AIRBOAT_PAGE_MOTOR_BENCH));
    if (audio != state->audio_open) {
        app_audio_view_set_open(state->audio, audio);
        state->audio_open = audio;
    }
    if (follow != state->follow_open) {
        if (follow) app_follow_view_open(state->follow);
        else app_follow_view_close(state->follow);
        state->follow_open = follow;
        state->tap_cancelled = true;
    }
    remember_error(state, ui_manual_control_open(&state->manual, flight));
    state->flight_open = flight;
}

static void navigate(struct app_airboat_ui *state, airboat_page_t page)
{
    if (state->pages.motion.settling || state->pages.motion.value == page) return;
    pause_wake(state);
    ui_follow_control_stop(&state->visual_follow);
    (void)ui_device_stop(&state->device);
    if (page==AIRBOAT_PAGE_FLIGHT || page==AIRBOAT_PAGE_MOTOR_BENCH)
        (void)ui_body_control_set_actions(&state->body,false,false);
    else if (page!=AIRBOAT_PAGE_HOME && page!=AIRBOAT_PAGE_BODY)
        ui_body_control_suspend_for_navigation(&state->body);
    ui_presence_poll(&state->presence, false, app_airboat_clock_now_ms());
    if (page != AIRBOAT_PAGE_HOME) state->pending_emote = NULL;
    if (page == AIRBOAT_PAGE_FLIGHT || page == AIRBOAT_PAGE_MOTOR_BENCH || page == AIRBOAT_PAGE_BODY)
        ui_remote_close(&state->remote);
    if (state->home_open) {
        remember_error(state, app_expression_view_set_home(state->face, false, app_airboat_clock_now_ms()));
        state->home_open = false;
    }
    state->tap_cancelled = true;
    ui_peripherals_open(&state->peripherals, false);
    remember_error(state, ui_motor_bench_open(&state->bench, false));
    remember_error(state, ui_manual_control_open(&state->manual, false));
    if (state->audio_open) {
        app_audio_view_set_open(state->audio, false);
        state->audio_open = false;
    }
    if (state->follow_open) {
        app_follow_view_close(state->follow);
        state->follow_open = false;
    }
    state->flight_open = false;
    remember_error(state, ui_navigation_open(&state->pages, page, app_airboat_clock_now_ms()));
    state->navigation = state->pages.motion;
}

static void navigation_tick(esp_gsp_handle_t ui, void *context)
{
    (void)ui;
    struct app_airboat_ui *state = context;
    remember_error(state, ui_navigation_tick(&state->pages, app_airboat_clock_now_ms()));
}

static bool slider_contains(int32_t x, int32_t y)
{
    return x >= AIRBOAT_SLIDER_X && x < AIRBOAT_SLIDER_X + AIRBOAT_SLIDER_WIDTH &&
        ((y >= AIRBOAT_VOLUME_Y && y < AIRBOAT_VOLUME_Y + AIRBOAT_SLIDER_HEIGHT) ||
         (y >= AIRBOAT_BRIGHTNESS_Y && y < AIRBOAT_BRIGHTNESS_Y + AIRBOAT_SLIDER_HEIGHT));
}

static void airboat_pointer(esp_gsp_handle_t ui, int32_t x, int32_t y,
                            bool pressed, void *ctx)
{
    (void)ui;
    struct app_airboat_ui *state = ctx;
    if (ui_manual_control_pointer(&state->manual, x, y, pressed, pressed && !state->pointer_down)) {
        state->tap_cancelled = true;
        state->pointer_down = pressed;
        return;
    }
    if (pressed && !state->pointer_down) {
        app_idle_play_interrupt(&state->idle_play);
        app_response_cancel_idle(&state->response);
        ui_body_control_cancel_episode(&state->body);
        app_response_triggers_interact(&state->triggers, app_airboat_clock_now_ms());
        state->down_x = x;
        state->down_y = y;
        state->slider_gesture = state->pages.motion.value == AIRBOAT_PAGE_SOUND_DISPLAY && slider_contains(x, y);
        state->tap_cancelled = !state->follow_open && !state->home_open;
        const bool performance_active=state->device.performing;
        if(ui_follow_control_enabled(&state->visual_follow)) {
            ui_follow_control_stop(&state->visual_follow);state->tap_cancelled=true;
        }
        if (ui_device_stop(&state->device)) state->tap_cancelled=true;
        if (performance_active) app_response_cancel_performance(&state->response);
        if (state->performance.owned) {
            app_response_cancel_performance(&state->response);
            ui_body_control_cancel_episode(&state->body);
            state->performance.owned=false;
            state->tap_cancelled=true;
        }
    }
    if (pressed && (abs(x - state->down_x) > TAP_TRAVEL_LIMIT ||
                    abs(y - state->down_y) > TAP_TRAVEL_LIMIT)) state->tap_cancelled = true;
    if (!pressed && state->pointer_down && !state->slider_gesture && !state->pages.motion.settling) {
        const int32_t dx = x - state->down_x;
        const int32_t dy = y - state->down_y;
        if (abs(dx) >= AIRBOAT_SWIPE_MIN_PX && abs(dx) > 2 * abs(dy)) {
            state->tap_cancelled = true;
            if (dx > 0) navigate(state, ui_navigation_parent(&state->pages,(airboat_page_t)state->pages.motion.value));
            else if (state->pages.motion.value == AIRBOAT_PAGE_HOME) navigate(state, AIRBOAT_PAGE_MENU);
        }
    }
    if (!pressed && state->pointer_down && !state->tap_cancelled &&
        abs(x - state->down_x) <= TAP_TRAVEL_LIMIT && abs(y - state->down_y) <= TAP_TRAVEL_LIMIT) {
        if (state->follow_open) app_follow_view_select(state->follow, x, y);
        else if (state->home_open && y >= 0 && y < (int32_t)AIRBOAT_SCREEN_SIDE &&
                 state->down_y >= 0 && state->down_y < (int32_t)AIRBOAT_SCREEN_SIDE) {
            app_expression_view_read(state->face, &state->face_snapshot);
            const uint32_t now_ms = app_airboat_clock_now_ms();
            if (ui_comfort_touch(&state->comfort, state->session, now_ms)) {
                queue_response_event(state, APP_RESPONSE_EVENT_CANCEL, NULL, false, now_ms);
            } else if (state->session) {
                const app_xiaozhi_voice_state_t voice=state->chat.voice_state;
                const bool active=state->presence.speaking ||
                    (voice>=APP_XIAOZHI_VOICE_PREPARING && voice<=APP_XIAOZHI_VOICE_DRAINING);
                if (!active && state->response_snapshot.recipe == APP_RESPONSE_PREVIEW) {
                    queue_response_event(state, APP_RESPONSE_EVENT_CANCEL, NULL, false, now_ms);
                } else {
                    if (active) queue_response_event(state, APP_RESPONSE_EVENT_CANCEL, NULL, false, now_ms);
                    if (active) (void)app_xiaozhi_post(state->session, APP_XIAOZHI_VOICE_CANCEL);
                    else (void)begin_conversation(state);
                }
            } else queue_response_event(state,
                state->response_snapshot.recipe == APP_RESPONSE_ACKNOWLEDGE
                    ? APP_RESPONSE_EVENT_CANCEL : APP_RESPONSE_EVENT_TOUCH,
                NULL, false, now_ms);
        }
    }
    state->pointer_down = pressed;
}

static void airboat_event(esp_gsp_handle_t ui, const esp_gsp_event_t *event,
                          void *ctx)
{
    (void)ui;
    struct app_airboat_ui *state = ctx;
    if (state->pages.motion.settling) return;
    airboat_page_t destination = AIRBOAT_PAGE_COUNT;
    const airboat_page_t current = (airboat_page_t)state->pages.motion.value;
    if (gsp_airboat_event_is_go_back(event)) destination = ui_navigation_parent(&state->pages,current);
    if (current == AIRBOAT_PAGE_FLIGHT && gsp_airboat_event_is_open_remote(event))
        destination = AIRBOAT_PAGE_REMOTE;
    if (current == AIRBOAT_PAGE_BODY && gsp_airboat_event_is_open_remote(event)) destination=AIRBOAT_PAGE_REMOTE;
    if (current == AIRBOAT_PAGE_BODY && gsp_airboat_event_is_body_manual(event)) destination=AIRBOAT_PAGE_FLIGHT;
    if (current == AIRBOAT_PAGE_BODY && gsp_airboat_event_is_body_profile(event)) destination=AIRBOAT_PAGE_MOTION_PROFILE;
    if (current == AIRBOAT_PAGE_BODY && gsp_airboat_event_is_body_home(event)) destination=AIRBOAT_PAGE_HOME;
    if (current == AIRBOAT_PAGE_BODY && gsp_airboat_event_is_body_prepare(event) &&
        ui_body_control_needs_installation(&state->body)) destination=AIRBOAT_PAGE_MOTION_PROFILE;
    if (current == AIRBOAT_PAGE_REMOTE && gsp_airboat_event_is_remote_home(event))
        destination = AIRBOAT_PAGE_HOME;
    if (current == AIRBOAT_PAGE_MENU) {
        if (gsp_airboat_event_is_open_follow(event)) destination = AIRBOAT_PAGE_FOLLOW;
        else if (gsp_airboat_event_is_open_flight(event)) destination = AIRBOAT_PAGE_BODY;
        else if (gsp_airboat_event_is_open_expressions(event)) destination = AIRBOAT_PAGE_EXPRESSIONS;
        else if (gsp_airboat_event_is_open_settings(event)) destination = AIRBOAT_PAGE_SETTINGS;
    } else if (current == AIRBOAT_PAGE_SETTINGS) {
        if (gsp_airboat_event_is_open_levels(event)) destination = AIRBOAT_PAGE_SOUND_DISPLAY;
        else if (gsp_airboat_event_is_open_connection(event)) destination = AIRBOAT_PAGE_CONNECTION;
        else if (gsp_airboat_event_is_open_tools(event)) destination = AIRBOAT_PAGE_TOOLS;
        else if (gsp_airboat_event_is_open_wake(event)) destination = AIRBOAT_PAGE_VOICE_WAKE;
    } else if (current == AIRBOAT_PAGE_TOOLS) {
        if (gsp_airboat_event_is_open_audio(event)) destination = AIRBOAT_PAGE_AUDIO;
        else if (gsp_airboat_event_is_open_motor_bench(event)) destination = AIRBOAT_PAGE_MOTOR_BENCH;
        else if (gsp_airboat_event_is_open_body(event)) destination=AIRBOAT_PAGE_MOTION_PROFILE;
        else if (gsp_airboat_event_is_open_peripherals(event)) destination=AIRBOAT_PAGE_PERIPHERALS;
    }
    if (destination < AIRBOAT_PAGE_COUNT) { navigate(state, destination); return; }
    if (current == AIRBOAT_PAGE_REMOTE && gsp_airboat_event_is_remote_toggle(event)) {
        ui_remote_toggle(&state->remote);
        return;
    }
    if (current == AIRBOAT_PAGE_PERIPHERALS && gsp_airboat_event_is_periph_toggle(event)) {
        ui_peripherals_toggle(&state->peripherals);
        return;
    }
    if (current == AIRBOAT_PAGE_PERIPHERALS && gsp_airboat_event_is_periph_servo(event)) {
        ui_peripherals_servo_test(&state->peripherals);
        return;
    }
    if (current == AIRBOAT_PAGE_VOICE_WAKE && state->settings && gsp_airboat_event_is_toggle_wake(event)) {
        (void)app_settings_read(state->settings, &state->settings_snapshot);
        (void)app_settings_set_wake(state->settings, !state->settings_snapshot.wake_enabled);
        refresh_settings(state);
        return;
    }
    if (current==AIRBOAT_PAGE_BODY || current==AIRBOAT_PAGE_MOTION_PROFILE) {
        ui_body_control_event(&state->body,event,current==AIRBOAT_PAGE_MOTION_PROFILE);
        return;
    }
    if (current == AIRBOAT_PAGE_MOTOR_BENCH) {
        remember_error(state, ui_motor_bench_event(&state->bench,event));
        return;
    }
    if (current == AIRBOAT_PAGE_SOUND_DISPLAY && state->settings) {
        int32_t value = 0;
        if (gsp_airboat_event_is_volume_change(event) &&
            gsp_airboat_volume_slider_get_value(state->ui,&value)==ESP_GSP_OK && value>=0 && value<=100)
            (void)app_settings_set(state->settings,APP_SETTINGS_VOLUME,(uint8_t)value);
        if (gsp_airboat_event_is_brightness_change(event) &&
            gsp_airboat_brightness_slider_get_value(state->ui,&value)==ESP_GSP_OK && value>=5 && value<=100)
            (void)app_settings_set(state->settings,APP_SETTINGS_BRIGHTNESS,(uint8_t)value);
    }
    if (state->navigation.value==AIRBOAT_PAGE_CONNECTION &&
        !state->navigation.dragging && !state->navigation.settling) {
        if (gsp_airboat_event_is_link_wifi(event)) {
            ui_remote_close(&state->remote);
            app_connection_view_action(state->connection,0U);
        }
        if (gsp_airboat_event_is_link_check(event)) app_connection_view_action(state->connection,1U);
        if (gsp_airboat_event_is_link_reconnect(event)) app_connection_view_action(state->connection,2U);
        if (gsp_airboat_event_is_link_stop(event)) app_connection_view_action(state->connection,3U);
    }
    if (state->audio_open) {
        if (gsp_airboat_event_is_audio_record(event)) app_audio_view_action(state->audio, APP_AUDIO_RECORD);
        else if (gsp_airboat_event_is_audio_play(event)) app_audio_view_action(state->audio, APP_AUDIO_PLAY);
        else if (gsp_airboat_event_is_audio_stop(event)) app_audio_view_action(state->audio, APP_AUDIO_STOP);
        else if (gsp_airboat_event_is_audio_clear(event)) app_audio_view_action(state->audio, APP_AUDIO_CLEAR);
    }
    const char *emote = NULL;
    bool listen = false;
    if (gsp_airboat_event_is_preview_idle(event)) emote = "idle";
    else if (gsp_airboat_event_is_preview_happy(event)) emote = "happy";
    else if (gsp_airboat_event_is_preview_full(event)) emote = "shocked";
    else if (gsp_airboat_event_is_preview_listen(event)) { emote = "idle"; listen = true; }
    else if (gsp_airboat_event_is_preview_sleep(event)) emote = "sleepy";
    else if (gsp_airboat_event_is_preview_think(event)) emote = "thinking";
    if (emote != NULL && state->navigation.value == AIRBOAT_PAGE_EXPRESSIONS &&
        !state->navigation.dragging && !state->navigation.settling) {
        state->pending_emote = emote;
        state->pending_listen = listen;
        navigate(state, AIRBOAT_PAGE_HOME);
        return;
    }
    if (state->flight_open)
        remember_error(state, ui_manual_control_event(&state->manual, event));
}

esp_gsp_err_t app_airboat_ui_create(esp_gsp_handle_t ui,
                                    app_motor_control_handle_t control,
                                    app_airboat_ui_handle_t *out_handle)
{
    return app_airboat_ui_create_with_audio(ui, control, NULL, out_handle);
}

esp_gsp_err_t app_airboat_ui_create_with_audio(esp_gsp_handle_t ui,
                                    app_motor_control_handle_t control,
                                    app_audio_handle_t audio,
                                    app_airboat_ui_handle_t *out_handle)
{
    return app_airboat_ui_create_connected(ui,control,audio,NULL,NULL,out_handle);
}

esp_gsp_err_t app_airboat_ui_create_connected(esp_gsp_handle_t ui,
    app_motor_control_handle_t control,app_audio_handle_t audio,app_network_handle_t network,
    app_xiaozhi_handle_t session,app_airboat_ui_handle_t *out_handle)
{
    return app_airboat_ui_create_configured(ui,control,audio,network,session,NULL,out_handle);
}

esp_gsp_err_t app_airboat_ui_create_configured(esp_gsp_handle_t ui,
    app_motor_control_handle_t control,app_audio_handle_t audio,app_network_handle_t network,
    app_xiaozhi_handle_t session,app_settings_handle_t settings,app_airboat_ui_handle_t *out_handle)
{
    return app_airboat_ui_create_observant(ui, control, audio, network, session, settings, NULL, out_handle);
}

esp_gsp_err_t app_airboat_ui_create_observant(esp_gsp_handle_t ui,
    app_motor_control_handle_t control,app_audio_handle_t audio,app_network_handle_t network,
    app_xiaozhi_handle_t session,app_settings_handle_t settings,app_imu_handle_t imu,
    app_airboat_ui_handle_t *out_handle)
{
    return app_airboat_ui_create_remote(ui, control, audio, network, session, settings, imu, NULL, out_handle);
}

esp_gsp_err_t app_airboat_ui_create_remote(esp_gsp_handle_t ui,
    app_motor_control_handle_t control, app_audio_handle_t audio, app_network_handle_t network,
    app_xiaozhi_handle_t session, app_settings_handle_t settings, app_imu_handle_t imu,
    app_remote_handle_t remote, app_airboat_ui_handle_t *out_handle)
{
    return app_airboat_ui_create_hardware(ui, control, audio, network, session, settings,
        imu, remote, NULL, out_handle);
}

esp_gsp_err_t app_airboat_ui_create_hardware(esp_gsp_handle_t ui,
    app_motor_control_handle_t control, app_audio_handle_t audio, app_network_handle_t network,
    app_xiaozhi_handle_t session, app_settings_handle_t settings, app_imu_handle_t imu,
    app_remote_handle_t remote, app_peripherals_handle_t peripherals,
    app_airboat_ui_handle_t *out_handle)
{
    if (!out_handle) {
        return ESP_GSP_ERR_INVALID_ARG;
    }
    *out_handle = NULL;
    if (!ui || !control) {
        return ESP_GSP_ERR_INVALID_ARG;
    }

    struct app_airboat_ui *state = calloc(1, sizeof(*state));
    if (!state) {
        return ESP_GSP_ERR_NO_MEM;
    }
    state->ui = ui;
    state->control = control;
    ui_motor_bench_init(&state->bench, ui, control);
    ui_manual_control_init(&state->manual, ui, control);
    ui_remote_init(&state->remote, ui, remote);
    ui_peripherals_init(&state->peripherals, ui, peripherals);
    ui_experience_init(&state->experience, remote, session);
    ui_experience_attach_audio(&state->experience,audio);
    state->session = session;
    state->settings = settings;
    ui_follow_control_init(&state->visual_follow,&state->body);
    state->device=(ui_device_t){.settings=settings,.audio=audio,.body=&state->body,
        .follow_apply=ui_follow_control_apply,.follow_context=&state->visual_follow};
    ui_body_control_init(&state->body,ui,control,settings,peripherals);
    state->audio_service = audio;
    state->shown_wake = -1;
    state->imu = imu;
    state->shown_volume = state->shown_brightness = 255U;
    ui_navigation_init(&state->pages, ui);
    const esp_gsp_err_t view_err = app_follow_view_create(ui, &state->follow);
    if (view_err != ESP_GSP_OK) { free(state); return view_err; }
    const uint32_t now_ms = app_airboat_clock_now_ms();
    app_response_triggers_init(&state->triggers, now_ms);
    app_idle_play_init(&state->idle_play, now_ms);
    if (app_companion_state_init(&state->companion, now_ms) != APP_COMPANION_STATE_OK ||
        !app_response_init(&state->response) ||
        !app_response_enable_variation(&state->response, now_ms ^ UINT32_C(0x6d2b79f5))) {
        (void)app_follow_view_destroy(&state->follow);
        free(state);
        return ESP_GSP_ERR_INVALID_STATE;
    }
    esp_gsp_err_t face_err = app_expression_view_create(ui, &state->face);
    if (face_err == ESP_GSP_OK) face_err = app_expression_view_set_home(state->face, true, now_ms);
    if (face_err != ESP_GSP_OK) {
        if (app_expression_view_destroy(&state->face) != ESP_GSP_OK) {
            *out_handle = state;
            return face_err;
        }
        (void)app_follow_view_destroy(&state->follow);
        free(state);
        return face_err;
    }
    state->home_open = true;
    refresh_ui(state);
    if (state->last_error != ESP_GSP_OK) {
        const esp_gsp_err_t err = state->last_error;
        if (app_expression_view_destroy(&state->face) != ESP_GSP_OK) { *out_handle = state; return err; }
        (void)app_follow_view_destroy(&state->follow);
        free(state);
        return err;
    }

    esp_gsp_err_t err = esp_gsp_on_event(ui, airboat_event, state);
    if (err != ESP_GSP_OK) {
        if (app_expression_view_destroy(&state->face) != ESP_GSP_OK) { *out_handle = state; return err; }
        (void)app_follow_view_destroy(&state->follow);
        free(state);
        return err;
    }
    err = esp_gsp_set_pointer_observer(ui, airboat_pointer, state);
    if (err != ESP_GSP_OK) {
        if (esp_gsp_on_event(ui, NULL, NULL) == ESP_GSP_OK) {
            if (app_expression_view_destroy(&state->face) != ESP_GSP_OK) { *out_handle = state; return err; }
            (void)app_follow_view_destroy(&state->follow);
            free(state);
            return err;
        }
        *out_handle = state;
        return err;
    }
    err = app_audio_view_create(ui, audio, &state->audio);
    if (err==ESP_GSP_OK) err=app_connection_view_create(ui,network,session,&state->connection);
    if (err != ESP_GSP_OK) {
        *out_handle = state;
        (void)app_airboat_ui_destroy(out_handle);
        return err;
    }
    state->timer = esp_gsp_timer_create(ui, AIRBOAT_TICK_MS, airboat_tick, state);
    if (!state->timer) {
        const esp_gsp_err_t pointer_err = esp_gsp_set_pointer_observer(ui, NULL, NULL);
        const esp_gsp_err_t detach_err = esp_gsp_on_event(ui, NULL, NULL);
        if (detach_err == ESP_GSP_OK && pointer_err == ESP_GSP_OK) {
            if (app_audio_view_destroy(&state->audio) != ESP_GSP_OK) { *out_handle = state; return ESP_GSP_ERR_NO_MEM; }
            app_connection_view_destroy(&state->connection);
            if (app_expression_view_destroy(&state->face) != ESP_GSP_OK) { *out_handle = state; return ESP_GSP_ERR_NO_MEM; }
            (void)app_follow_view_destroy(&state->follow);
            free(state);
            return ESP_GSP_ERR_NO_MEM;
        }
        *out_handle = state;
        return detach_err != ESP_GSP_OK ? detach_err : pointer_err;
    }
    state->navigation_timer = esp_gsp_timer_create(ui, AIRBOAT_NAVIGATION_FRAME_MS, navigation_tick, state);
    if (!state->navigation_timer) {
        *out_handle = state;
        (void)app_airboat_ui_destroy(out_handle);
        return ESP_GSP_ERR_NO_MEM;
    }
    *out_handle = state;
    return ESP_GSP_OK;
}

esp_gsp_err_t app_airboat_ui_read(app_airboat_ui_handle_t handle,
                                  app_airboat_ui_snapshot_t *out_snapshot)
{
    if (!handle || !out_snapshot) {
        return ESP_GSP_ERR_INVALID_ARG;
    }
    *out_snapshot = (app_airboat_ui_snapshot_t) {
        .motion=handle->body.snapshot,
        .peripherals=handle->peripherals.snapshot,
        .safety = handle->snapshot,
        .last_error = handle->last_error,
        .page = handle->navigation.value,
        .page_target = handle->pages.motion.target,
        .transitioning = handle->pages.motion.settling,
        .follow_page = handle->follow_open,
        .expression_page = handle->navigation.value == AIRBOAT_PAGE_EXPRESSIONS,
        .audio_page = handle->audio_open,
        .connection_page=handle->navigation.value==AIRBOAT_PAGE_CONNECTION,
        .settings_page=handle->navigation.value==AIRBOAT_PAGE_SOUND_DISPLAY,
        .settings=handle->settings_snapshot,
        .wake=handle->wake,
        .wake_starts=handle->wake_starts,
    };
    (void)app_motor_control_read_bench(handle->control, &out_snapshot->motor_bench);
    (void)app_motor_control_read_manual(handle->control, &out_snapshot->manual);
    out_snapshot->remote = handle->remote.snapshot;
    out_snapshot->experience = handle->experience.scene.view;
    app_follow_view_read(handle->follow, &out_snapshot->target);
    app_expression_view_read(handle->face, &out_snapshot->face);
    app_audio_view_read(handle->audio, &out_snapshot->audio);
    if (!handle->audio_open && handle->audio_service)
        (void)app_audio_read(handle->audio_service,&out_snapshot->audio);
    app_connection_view_read(handle->connection,&out_snapshot->network,&out_snapshot->session);
    out_snapshot->subtitles_visible=handle->subtitles.visible;
    out_snapshot->subtitle_page=handle->subtitles.page;
    out_snapshot->subtitle_pages=handle->subtitles.pages;
    memcpy(out_snapshot->subtitle_line,handle->subtitles.line,sizeof(out_snapshot->subtitle_line));
    memcpy(out_snapshot->subtitle_emotion,handle->subtitles.emotion,sizeof(out_snapshot->subtitle_emotion));
    out_snapshot->response = handle->response_snapshot;
    out_snapshot->choreography_state=(uint8_t)handle->body.choreography.view.state;
    out_snapshot->choreography_action=(uint8_t)handle->body.choreography.view.action;
    out_snapshot->choreography_stage=handle->body.choreography.view.stage;
    out_snapshot->choreography_active=handle->body.choreography.view.active;
    out_snapshot->choreography_yaw=handle->body.choreography.view.yaw_deg;
    out_snapshot->choreography_height=handle->body.choreography.view.height_cm;
    out_snapshot->tilt_responses = handle->triggers.tilt_count;
    out_snapshot->idle_responses = handle->triggers.idle_count;
    out_snapshot->posture_ready = handle->triggers.baseline_ready;
    out_snapshot->posture_armed = handle->triggers.armed;
    out_snapshot->person_entries = handle->presence.reaction_count;
    out_snapshot->person_frames = handle->presence.sequence;
    out_snapshot->presence = (uint8_t)handle->presence.visible;
    out_snapshot->background_camera = handle->presence.camera != NULL;
    out_snapshot->idle_play_count = handle->idle_play.count;
    if (handle->idle_play.waiting) {
        const uint32_t elapsed = app_airboat_clock_now_ms() - handle->idle_play.wait_started_ms;
        if (elapsed < handle->idle_play.wait_ms)
            out_snapshot->idle_play_remaining_ms = handle->idle_play.wait_ms - elapsed;
    }
    return ESP_GSP_OK;
}

esp_gsp_err_t app_airboat_ui_destroy(app_airboat_ui_handle_t *handle)
{
    if (!handle) {
        return ESP_GSP_ERR_INVALID_ARG;
    }
    struct app_airboat_ui *state = *handle;
    if (!state) {
        return ESP_GSP_OK;
    }
    pause_wake(state);
    ui_peripherals_open(&state->peripherals, false);
    (void)ui_device_stop(&state->device);
    ui_presence_poll(&state->presence, false, app_airboat_clock_now_ms());
    if (state->presence.camera) return ESP_GSP_ERR_INVALID_STATE;
    ui_remote_close(&state->remote);
    (void)app_motor_control_post(state->control, APP_MOTOR_CONTROL_ACTION_DISARM);
    app_connection_view_destroy(&state->connection);
    esp_gsp_err_t err = app_expression_view_destroy(&state->face);
    if (err != ESP_GSP_OK) return err;
    err = app_audio_view_destroy(&state->audio);
    if (err != ESP_GSP_OK) return err;
    err = app_follow_view_destroy(&state->follow);
    if (err != ESP_GSP_OK) return err;
    err = esp_gsp_set_pointer_observer(state->ui, NULL, NULL);
    if (err != ESP_GSP_OK) return err;
    err = esp_gsp_on_event(state->ui, NULL, NULL);
    if (err != ESP_GSP_OK) {
        return err;
    }
    if (state->navigation_timer) {
        err = esp_gsp_timer_delete(state->ui, state->navigation_timer);
        if (err != ESP_GSP_OK) return err;
    }
    if (state->timer) {
        err = esp_gsp_timer_delete(state->ui, state->timer);
        if (err != ESP_GSP_OK) {
            return err;
        }
    }
    free(state);
    *handle = NULL;
    return ESP_GSP_OK;
}
