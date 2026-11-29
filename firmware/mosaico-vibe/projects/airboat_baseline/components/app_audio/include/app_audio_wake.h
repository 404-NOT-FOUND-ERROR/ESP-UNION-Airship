// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "app_audio.h"

typedef enum { APP_AUDIO_WAKE_OFF, APP_AUDIO_WAKE_STARTING, APP_AUDIO_WAKE_LISTENING,
    APP_AUDIO_WAKE_DETECTED, APP_AUDIO_WAKE_ERROR } app_audio_wake_state_t;
typedef struct {
    app_audio_wake_state_t state;
    app_audio_result_t error;
    uint32_t generation, detections, frames, max_detect_us, short_reads, detected_ms;
    bool window, event_pending, simulated;
} app_audio_wake_snapshot_t;
typedef struct { uint32_t generation, detected_ms; } app_audio_wake_event_t;

/* Thread-safe/nonblocking. The GSP owner opens a window only on the quiet home
 * page. Every transition invalidates earlier events. Voice/local I/O preempts
 * the window; the audio worker closes its capture before granting that I/O. */
app_audio_result_t app_audio_wake_set_window(app_audio_handle_t audio, bool open);
app_audio_result_t app_audio_wake_read(app_audio_handle_t audio, app_audio_wake_snapshot_t *out);
/* Single consumer (GSP owner). EMPTY includes invalidated/consumed events. */
app_audio_result_t app_audio_wake_take(app_audio_handle_t audio, app_audio_wake_event_t *out);
