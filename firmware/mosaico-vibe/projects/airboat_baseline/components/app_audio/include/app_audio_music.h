// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "app_audio.h"
#define APP_AUDIO_MUSIC_SAMPLE_RATE 24000U
typedef enum {
    APP_AUDIO_TRACK_CLOUD, APP_AUDIO_TRACK_COFFIN, APP_AUDIO_TRACK_GENERAL,
    APP_AUDIO_TRACK_IMPERIAL, APP_AUDIO_TRACK_COUNT
} app_audio_track_id_t;
/* Thread-safe bounded mailbox; selection travels atomically with PLAY. */
app_audio_result_t app_audio_play_music(app_audio_handle_t, app_audio_track_id_t);
