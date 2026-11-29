// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "app_motor_control.h"
#include "app_motor_motion.h"
#include "app_remote.h"
#include "app_person_follow.h"
#include "app_expression_player.h"
#include "app_audio.h"
#include "app_audio_wake.h"
#include "app_network.h"
#include "app_xiaozhi.h"
#include "app_settings.h"
#include "app_response.h"
#include "app_imu.h"
#include "app_peripherals.h"
#include "esp_gsp.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct app_airboat_ui *app_airboat_ui_handle_t;

/** Before GSP startup: create a catalog borrowing immutable flash font data. */
esp_gsp_err_t app_airboat_ui_configure_font(esp_gsp_config_t *config,gsp_font_catalog_t **out);
/** Release only after the borrowing GSP instance has stopped successfully. */
void app_airboat_ui_release_font(gsp_font_catalog_t *font);

typedef struct {
    app_motor_motion_snapshot_t motion;
    uint8_t choreography_state, choreography_action, choreography_stage;
    bool choreography_active;
    float choreography_yaw, choreography_height;
    app_motor_safety_snapshot_t safety;
    app_motor_control_bench_snapshot_t motor_bench;
    app_motor_control_manual_snapshot_t manual;
    app_remote_snapshot_t remote;
    app_peripherals_snapshot_t peripherals;
    app_experience_snapshot_t experience;
    esp_gsp_err_t last_error;
    uint16_t page;
    uint16_t page_target;
    bool transitioning;
    bool follow_page;
    app_person_follow_snapshot_t target;
    app_expression_player_snapshot_t face;
    bool expression_page;
    bool audio_page;
    app_audio_snapshot_t audio;
    bool connection_page;
    app_network_snapshot_t network;
    app_xiaozhi_snapshot_t session;
    bool settings_page;
    app_settings_snapshot_t settings;
    app_audio_wake_snapshot_t wake;
    uint32_t wake_starts;
    bool subtitles_visible;
    uint16_t subtitle_page, subtitle_pages;
    char subtitle_line[2][136];
    char subtitle_emotion[APP_XIAOZHI_EMOTION_BYTES];
    app_response_snapshot_t response;
    uint32_t tilt_responses, idle_responses;
    bool posture_ready, posture_armed;
    uint32_t person_entries, person_frames;
    uint8_t presence;
    bool background_camera;
    uint32_t idle_play_count, idle_play_remaining_ms;
} app_airboat_ui_snapshot_t;

/** Create the GSP view; the caller owns the independent control service. */
esp_gsp_err_t app_airboat_ui_create(esp_gsp_handle_t ui,
                                    app_motor_control_handle_t control,
                                    app_airboat_ui_handle_t *out_handle);

/** Borrow the composition root's audio service. NULL preserves create() behavior. */
esp_gsp_err_t app_airboat_ui_create_with_audio(esp_gsp_handle_t ui,
                                    app_motor_control_handle_t control,
                                    app_audio_handle_t audio,
                                    app_airboat_ui_handle_t *out_handle);

/** Borrow boot-lifetime network/session owners; UI only posts requests and reads snapshots. */
esp_gsp_err_t app_airboat_ui_create_connected(esp_gsp_handle_t ui,
    app_motor_control_handle_t control,app_audio_handle_t audio,app_network_handle_t network,
    app_xiaozhi_handle_t session,app_airboat_ui_handle_t *out_handle);
/** Full composition; settings is borrowed and outlives the view. */
esp_gsp_err_t app_airboat_ui_create_configured(esp_gsp_handle_t ui,
    app_motor_control_handle_t control,app_audio_handle_t audio,app_network_handle_t network,
    app_xiaozhi_handle_t session,app_settings_handle_t settings,app_airboat_ui_handle_t *out_handle);

/** Full composition with a borrowed IMU owner; NULL keeps idle-only responses. */
esp_gsp_err_t app_airboat_ui_create_observant(esp_gsp_handle_t ui,
    app_motor_control_handle_t control,app_audio_handle_t audio,app_network_handle_t network,
    app_xiaozhi_handle_t session,app_settings_handle_t settings,app_imu_handle_t imu,
    app_airboat_ui_handle_t *out_handle);

/** Full composition including a borrowed phone service; NULL keeps local control. */
esp_gsp_err_t app_airboat_ui_create_remote(esp_gsp_handle_t ui,
    app_motor_control_handle_t control, app_audio_handle_t audio, app_network_handle_t network,
    app_xiaozhi_handle_t session, app_settings_handle_t settings, app_imu_handle_t imu,
    app_remote_handle_t remote, app_airboat_ui_handle_t *out_handle);

/** Full composition with an optional borrowed peripheral diagnostic owner. */
esp_gsp_err_t app_airboat_ui_create_hardware(esp_gsp_handle_t ui,
    app_motor_control_handle_t control, app_audio_handle_t audio, app_network_handle_t network,
    app_xiaozhi_handle_t session, app_settings_handle_t settings, app_imu_handle_t imu,
    app_remote_handle_t remote, app_peripherals_handle_t peripherals,
    app_airboat_ui_handle_t *out_handle);

/** Copy the last safety snapshot; call on the GSP owner loop. */
esp_gsp_err_t app_airboat_ui_read(app_airboat_ui_handle_t handle,
                                  app_airboat_ui_snapshot_t *out_snapshot);

/** Detach callbacks and release the timer and safety controller. */
esp_gsp_err_t app_airboat_ui_destroy(app_airboat_ui_handle_t *handle);

#ifdef __cplusplus
}
#endif
