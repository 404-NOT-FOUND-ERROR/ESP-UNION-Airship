// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "app_xiaozhi.h"
#include "app_settings.h"
#include "app_audio_music.h"
#include "ui_body_actions.h"

typedef enum {
    UI_DEVICE_NONE, UI_DEVICE_HOME, UI_DEVICE_CAMERA,
    UI_DEVICE_LISTEN, UI_DEVICE_PERFORM_LOOK, UI_DEVICE_PERFORM_SWAY,
    UI_DEVICE_PERFORM_BUBBLE, UI_DEVICE_PERFORM_PEEK
} ui_device_destination_t;

typedef struct {
    app_settings_handle_t settings;
    app_audio_handle_t audio;
    ui_body_control_t *body;
    app_voice_device_apply_t follow_apply;
    void *follow_context;
    app_audio_snapshot_t music_snapshot;
    const app_xiaozhi_snapshot_t *chat; /* Borrowed only for this GSP tick. */
    app_voice_device_operation_t operation;
    uint32_t generation, requested_ms, now_ms;
    int requested_value;
    app_audio_track_id_t music_track;
    bool home, pending, music, music_started, music_recovering, action_start_pending;
    bool performing, perform_seen, perform_suppressed;
    uint32_t perform_started_ms;
    uint32_t action_generation, action_requested_ms, music_requested_ms;
} ui_device_t;

/* GSP owner only; actual I/O stays with settings/audio/camera owners. */
app_voice_device_reply_t ui_device_apply(void *, const app_voice_device_request_t *);
/* Returns a deferred destination after the confirmed reply drains. */
ui_device_destination_t ui_device_tick(ui_device_t *, const app_xiaozhi_snapshot_t *, bool home, uint32_t now);
bool ui_device_stop(ui_device_t *);
bool ui_device_busy(const ui_device_t *);
