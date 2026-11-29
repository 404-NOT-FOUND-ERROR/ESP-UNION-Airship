// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define APP_AUDIO_SAMPLE_RATE 16000U
#define APP_AUDIO_RECORD_MS 3000U
#define APP_AUDIO_BLOCK_SAMPLES 320U
#define APP_AUDIO_CAPACITY_SAMPLES (APP_AUDIO_SAMPLE_RATE * APP_AUDIO_RECORD_MS / 1000U)

typedef struct app_audio *app_audio_handle_t;
typedef enum {
    APP_AUDIO_OK, APP_AUDIO_INVALID_ARGUMENT, APP_AUDIO_NO_MEMORY,
    APP_AUDIO_BUSY, APP_AUDIO_INVALID_STATE, APP_AUDIO_IO_ERROR, APP_AUDIO_TIMEOUT,
    APP_AUDIO_EMPTY, APP_AUDIO_FULL, APP_AUDIO_STALE
} app_audio_result_t;
typedef struct {
    uint8_t requested_percent, applied_percent;
    bool pending;
    app_audio_result_t error;
} app_audio_volume_t;
typedef enum {
    APP_AUDIO_IDLE, APP_AUDIO_RECORDING, APP_AUDIO_PLAYING,
    APP_AUDIO_DRAINING, APP_AUDIO_ERROR
} app_audio_state_t;
typedef enum {
    APP_AUDIO_RECORD, APP_AUDIO_PLAY, APP_AUDIO_STOP, APP_AUDIO_CLEAR,
    APP_AUDIO_PLAY_OPUS, APP_AUDIO_CHIME, APP_AUDIO_MUSIC
} app_audio_action_t;

typedef struct {
    app_audio_state_t state;
    app_audio_result_t error;
    uint32_t generation;
    uint32_t recorded_ms;
    uint32_t progress_ms;
    uint32_t music_duration_ms;
    uint32_t music_sample_rate;
    uint32_t music_underruns;
    uint8_t music_id; /* app_audio_track_id_t; meaningful when local_music. */
    uint32_t sample_count;
    uint32_t completed_recordings;
    uint32_t completed_playbacks;
    uint32_t cancellations;
    uint32_t clipped_samples;
    uint32_t opus_packets;
    uint32_t opus_bytes;
    uint32_t opus_decoded_packets;
    uint16_t opus_tx_high_water;
    uint16_t opus_rx_high_water;
    uint16_t opus_delay_samples;
    uint16_t peak_permille; /* absolute PCM peak, 0..1000 */
    bool opus_playback;
    bool opus_drained;
    bool local_music;
    bool ready;
    bool pending;
    bool simulated; /* PC adapter supplies synthetic PCM, no host microphone. */
} app_audio_snapshot_t;

/** Start the owner worker; local/live requests and wake windows open hardware. */
app_audio_result_t app_audio_create(app_audio_handle_t *out);
/** One pending action; STOP/CLEAR discard it and take priority. */
app_audio_result_t app_audio_post(app_audio_handle_t handle, app_audio_action_t action);
/** Copy a synchronized snapshot; never exposes mutable PCM. */
app_audio_result_t app_audio_read(app_audio_handle_t handle, app_audio_snapshot_t *out);
/** Thread-safe mailbox. The audio owner alone changes codec gain (0=mute, 100=max). */
app_audio_result_t app_audio_set_volume(app_audio_handle_t handle, uint8_t percent);
app_audio_result_t app_audio_read_volume(app_audio_handle_t handle, app_audio_volume_t *out);
/** Quiesce callers first. A timeout retains the handle for a later retry. */
app_audio_result_t app_audio_destroy(app_audio_handle_t *handle);

#ifdef __cplusplus
}
#endif
