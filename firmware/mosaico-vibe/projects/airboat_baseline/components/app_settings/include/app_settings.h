// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "app_audio.h"
#include "app_motion_profile.h"

#ifdef __cplusplus
extern "C" {
#endif

#define APP_SETTINGS_DEFAULT_PERCENT 20U
#define APP_SETTINGS_MIN_BRIGHTNESS 5U
typedef struct app_settings *app_settings_handle_t;
typedef enum { APP_SETTINGS_VOLUME, APP_SETTINGS_BRIGHTNESS } app_settings_channel_t;
typedef enum { APP_SETTINGS_OK, APP_SETTINGS_ARGUMENT, APP_SETTINGS_MEMORY,
               APP_SETTINGS_IO, APP_SETTINGS_TIMEOUT } app_settings_result_t;
typedef struct {
    uint8_t volume_percent;     /* Requested, 0..100; zero is muted. */
    uint8_t brightness_percent; /* Requested, 5..100. */
    uint8_t applied_volume, applied_brightness;
    bool pending, saved, simulated;
    bool wake_enabled; /* Local standby detection; persisted separately. */
    app_settings_result_t error;
} app_settings_snapshot_t;

/** One boot-lifetime owner. Borrows audio; applies output changes and saves after
 * 1s without edits, while audio is idle. Owns ab_ui/levels and ab_ui/wake. */
app_settings_result_t app_settings_create(app_audio_handle_t audio, app_settings_handle_t *out);
/** Thread-safe, nonblocking request; last value wins. */
app_settings_result_t app_settings_set(app_settings_handle_t handle, app_settings_channel_t channel, uint8_t percent);
app_settings_result_t app_settings_set_wake(app_settings_handle_t handle, bool enabled);
app_settings_result_t app_settings_read(app_settings_handle_t handle, app_settings_snapshot_t *out);
/** Quiesce UI callers first. Timeout retains the handle. */
app_settings_result_t app_settings_destroy(app_settings_handle_t *handle);

/* Installation profile is independently saved and read back by the settings worker.
 * Save requests must be made with motion stopped; prepare only after saved=true. */
typedef struct {
    app_motion_profile_t profile;
    bool saved;
    uint32_t revision;
    app_settings_result_t error;
} app_settings_motion_t;
app_settings_result_t app_settings_set_motion(app_settings_handle_t handle, const app_motion_profile_t *profile);
app_settings_result_t app_settings_read_motion(app_settings_handle_t handle, app_settings_motion_t *out);

#ifdef __cplusplus
}
#endif
