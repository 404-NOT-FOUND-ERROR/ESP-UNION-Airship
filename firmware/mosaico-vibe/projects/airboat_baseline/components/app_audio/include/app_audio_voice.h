// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "app_audio.h"
#include "app_audio_opus.h"

#ifdef __cplusplus
extern "C" {
#endif

#define APP_AUDIO_VOICE_RX_PACKETS 128U
#define APP_AUDIO_VOICE_TX_PACKETS 128U /* 7.68s, including first words while reconnecting. */
#define APP_AUDIO_VOICE_LOCAL_WAIT_MS 6000U
#define APP_AUDIO_VOICE_MAX_LISTEN_MS 30000U

typedef enum {
    APP_AUDIO_VOICE_IDLE, APP_AUDIO_VOICE_LISTENING, APP_AUDIO_VOICE_FINISHING,
    APP_AUDIO_VOICE_WAITING, APP_AUDIO_VOICE_PLAYING, APP_AUDIO_VOICE_DRAINING,
    APP_AUDIO_VOICE_COMPLETE, APP_AUDIO_VOICE_CANCELLED, APP_AUDIO_VOICE_ERROR
} app_audio_voice_state_t;

typedef struct {
    app_audio_voice_state_t state;
    app_audio_result_t error;
    uint32_t generation;
    uint32_t captured_samples;
    uint32_t capture_started_ms;
    uint32_t played_samples;
    uint32_t encoded_packets;
    uint32_t decoded_packets;
    uint32_t playback_rate;
    uint32_t worker_step_max_ms; /* Includes I2S waits, codec work and open/close. */
    uint32_t received_packets;
    uint32_t rx_gap_max_ms;
    uint32_t playback_wait_ms;
    uint32_t underruns;
    uint32_t silence_samples;
    uint16_t tx_queued;
    uint16_t rx_queued;
    uint16_t tx_high_water;
    uint16_t rx_high_water;
    uint16_t peak_permille;
    bool tx_finished; /* Encoder tail has reached the transport queue. */
    bool input_finished; /* TTS stop received; local playback may continue. */
    bool pending;
} app_audio_voice_snapshot_t;

/** Reserve the existing audio owner for one voice turn; no I/O on caller. */
app_audio_result_t app_audio_voice_start(app_audio_handle_t audio, uint32_t generation,
                                       app_opus_format_t downstream);
/** Begin local capture immediately, with a 6s negotiation deadline and bounded TX. */
app_audio_result_t app_audio_voice_prepare(app_audio_handle_t audio, uint32_t generation);
/** Reserve a receive-first turn. No microphone capture or uplink is started. */
app_audio_result_t app_audio_voice_prepare_reply(app_audio_handle_t audio, uint32_t generation);
/** Queue negotiated RX format before TTS; preserves the already captured uplink. */
app_audio_result_t app_audio_voice_set_downstream(app_audio_handle_t audio, uint32_t generation,
                                                app_opus_format_t downstream);
/** End microphone capture and flush its final Opus frames. */
app_audio_result_t app_audio_voice_finish(app_audio_handle_t audio, uint32_t generation);
/** Copy one uplink packet; EMPTY means poll later. Never invokes codec/network. */
app_audio_result_t app_audio_voice_take(app_audio_handle_t audio, uint32_t generation,
                                      app_opus_packet_t *packet);
/** Callback-safe bounded copies. Start also finishes RX; playback waits for its tail.
 * Reply start precedes packets; end follows packets. */
app_audio_result_t app_audio_voice_reply(app_audio_handle_t audio, uint32_t generation, bool end);
app_audio_result_t app_audio_voice_push(app_audio_handle_t audio, uint32_t generation,
                                      const uint8_t *data, size_t size);
/** Priority cancel; drops the lease's queued data and mutes on the next owner step. */
app_audio_result_t app_audio_voice_cancel(app_audio_handle_t audio, uint32_t generation);
app_audio_result_t app_audio_voice_read(app_audio_handle_t audio, app_audio_voice_snapshot_t *out);

#ifdef __cplusplus
}
#endif
