// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "app_body_response.h"
#include "app_audio.h"
#include "ui_body_actions.h"
#include "app_motor_motion.h"
#include "app_settings.h"
#include "app_peripherals.h"
#include "esp_gsp.h"
#include "app_body_choreography.h"

typedef enum {
    UI_BODY_OFF, UI_BODY_STARTING, UI_BODY_ON, UI_BODY_SUSPENDED, UI_BODY_FAILED
} ui_body_session_t;

struct ui_body_control {
    esp_gsp_handle_t ui;
    app_motor_control_handle_t motor;
    app_settings_handle_t settings;
    app_peripherals_handle_t peripherals;
    app_body_response_t adapter;
    app_body_response_snapshot_t candidate;
    app_response_t motion_response_owner;
    app_response_snapshot_t motion_response;
    app_companion_state_snapshot_t motion_companion;
    app_body_choreography_t choreography;
    uint32_t choreography_revision, completed_body_revision;
    bool choreography_page, choreography_owned, clip_active;
    app_motor_motion_snapshot_t snapshot;
    app_settings_motion_t saved;
    app_motion_profile_t draft;
    app_motor_motion_command_t command;
    app_motor_safety_snapshot_t safety;
    app_body_response_config_t config;
    uint64_t generation, sequence;
    uint32_t response_revision, enable_started_ms;
    float music_anchor;
    bool was_prepared, editing, shown_enabled;
    ui_body_session_t session;
    bool music_active, music_seen;
    uint8_t music_id;
    const char *shown_primary;
    char line[160], shown_status[160], shown_pose[160];
    char shown_output[160];
};

void ui_body_control_init(ui_body_control_t *view, esp_gsp_handle_t ui,
    app_motor_control_handle_t motor, app_settings_handle_t settings,
    app_peripherals_handle_t peripherals);
void ui_body_control_stop(ui_body_control_t *view);
void ui_body_control_cancel_episode(ui_body_control_t *view);
void ui_body_control_suspend_for_navigation(ui_body_control_t *view);
const char *ui_body_control_music_emote(uint8_t music_id, uint32_t progress_ms);
void ui_body_control_poll(ui_body_control_t *view, app_companion_state_t *companion, uint32_t now_ms);
void ui_body_control_submit(ui_body_control_t *view, const app_response_t *response_owner,
    const app_response_snapshot_t *response, const app_companion_state_snapshot_t *companion,
    const app_audio_snapshot_t *music, bool home, bool action_page, uint64_t now_us);
esp_gsp_err_t ui_body_control_tick(ui_body_control_t *view, bool page, bool profile_page);
void ui_body_control_event(ui_body_control_t *view, const esp_gsp_event_t *event, bool profile_page);
