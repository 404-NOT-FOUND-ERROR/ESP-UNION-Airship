// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "app_activity.h"
#include "app_network.h"
#include "app_audio.h"
#include "app_xiaozhi_dialogue.h"
#include "app_xiaozhi_time.h"
#include "app_xiaozhi_device.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct app_xiaozhi *app_xiaozhi_handle_t;
typedef struct {
    const uint8_t *data;
    size_t size; /**< Consecutive 16 kHz mono 60 ms Opus packets with LE16 lengths. */
    bool one_shot; /**< Return to idle after playback drains; do not open the mic. */
} app_xiaozhi_prompt_t;
typedef enum {
    APP_XIAOZHI_OFFLINE, APP_XIAOZHI_REGISTERING, APP_XIAOZHI_BINDING,
    APP_XIAOZHI_CONNECTING, APP_XIAOZHI_READY, APP_XIAOZHI_CHECKING,
    APP_XIAOZHI_CHECKED, APP_XIAOZHI_RETRY, APP_XIAOZHI_STOPPED, APP_XIAOZHI_ERROR,
    APP_XIAOZHI_STANDBY
} app_xiaozhi_state_t;
typedef enum {
    APP_XIAOZHI_RECONNECT, APP_XIAOZHI_CHECK_LINK, APP_XIAOZHI_STOP,
    APP_XIAOZHI_VOICE_START, APP_XIAOZHI_VOICE_FINISH, APP_XIAOZHI_VOICE_CANCEL
} app_xiaozhi_action_t;
typedef enum {
    APP_XIAOZHI_VOICE_IDLE, APP_XIAOZHI_VOICE_PREPARING, APP_XIAOZHI_VOICE_LISTENING,
    APP_XIAOZHI_VOICE_SENDING, APP_XIAOZHI_VOICE_THINKING, APP_XIAOZHI_VOICE_SPEAKING,
    APP_XIAOZHI_VOICE_DRAINING, APP_XIAOZHI_VOICE_COMPLETE,
    APP_XIAOZHI_VOICE_CANCELLED, APP_XIAOZHI_VOICE_FAILED
} app_xiaozhi_voice_state_t;
typedef enum {
    APP_XIAOZHI_OK, APP_XIAOZHI_ARGUMENT, APP_XIAOZHI_MEMORY,
    APP_XIAOZHI_BUSY, APP_XIAOZHI_IO, APP_XIAOZHI_TIMEOUT
} app_xiaozhi_result_t;

typedef enum {
    APP_XIAOZHI_PHOTO_IDLE, APP_XIAOZHI_PHOTO_CAPTURING, APP_XIAOZHI_PHOTO_EXPLAINING,
    APP_XIAOZHI_PHOTO_COMPLETE, APP_XIAOZHI_PHOTO_CANCELLED, APP_XIAOZHI_PHOTO_FAILED,
    APP_XIAOZHI_PHOTO_COUNTDOWN, APP_XIAOZHI_PHOTO_SAVING
} app_xiaozhi_photo_state_t;
typedef bool (*app_xiaozhi_photo_sink_t)(void *context, uint8_t *jpeg, size_t bytes);
typedef struct {
    app_xiaozhi_photo_sink_t photo;
    app_activity_apply_t activity;
    void *context;
} app_xiaozhi_tools_t;
typedef struct {
    app_xiaozhi_state_t state;
    int32_t error;
    uint32_t generation;
    uint32_t attempts;
    uint32_t link_checks;
    uint32_t sample_rate;
    uint32_t frame_ms;
    uint32_t received_packets;
    bool websocket;
    bool simulated;
    char activation_code[32];
    app_xiaozhi_voice_state_t voice_state;
    uint32_t voice_generation;
    uint32_t completed_turns;
    uint32_t sent_packets;
    uint32_t played_samples;
    uint16_t voice_rx_high_water;
    uint16_t voice_tx_high_water;
    bool vision_ready;
    app_xiaozhi_photo_state_t photo_state;
    uint32_t photo_generation;
    uint32_t photo_count;
    int32_t photo_error;
    uint8_t photo_seconds;
} app_xiaozhi_snapshot_t;
/** Singleton protocol owner. Borrow network until destroy; independent NVS identity. */
app_xiaozhi_result_t app_xiaozhi_create(app_network_handle_t network,app_xiaozhi_handle_t *out);
/** Borrow the unique audio owner for C2; caller destroys session before audio. */
app_xiaozhi_result_t app_xiaozhi_create_with_audio(app_network_handle_t network, app_audio_handle_t audio,
                                                 app_xiaozhi_handle_t *out);
/** Bind an optional JPEG sink for the session lifetime. NULL/0 probes capacity;
 * a successful call with data moves the allocation to the sink. */
app_xiaozhi_result_t app_xiaozhi_create_with_photo(app_network_handle_t network, app_audio_handle_t audio,
    app_xiaozhi_photo_sink_t sink, void *context, app_xiaozhi_handle_t *out);
/** Copies the callback configuration. The callback context must outlive Xiaozhi. */
app_xiaozhi_result_t app_xiaozhi_create_with_tools(app_network_handle_t network, app_audio_handle_t audio,
    const app_xiaozhi_tools_t *tools, app_xiaozhi_handle_t *out);
/** CHECK_LINK opens a standby session. STOP wins over pending commands; never blocks GSP. */
app_xiaozhi_result_t app_xiaozhi_post(app_xiaozhi_handle_t handle,app_xiaozhi_action_t action);
/** Send a trusted scene prompt over the Xiaozhi audio channel without opening the mic.
 * The prompt and its packet storage must be immutable for the lifetime of the service.
 * BUSY leaves the current turn intact. The generation identifies the admitted turn. */
app_xiaozhi_result_t app_xiaozhi_prompt(app_xiaozhi_handle_t handle,
                                       const app_xiaozhi_prompt_t *prompt, uint32_t *generation);
app_xiaozhi_result_t app_xiaozhi_read(app_xiaozhi_handle_t handle,app_xiaozhi_snapshot_t *out);
/** Copy current turn text/cues. Caller owns the output buffer; no I/O or allocation. */
app_xiaozhi_result_t app_xiaozhi_read_dialogue(app_xiaozhi_handle_t handle,app_xiaozhi_dialogue_t *out);
/** Poll the bounded tool mailbox. Apply must be local and bounded, with no session calls. */
void app_xiaozhi_service_time(app_xiaozhi_handle_t handle, app_voice_time_apply_t apply, void *context);
void app_xiaozhi_service_device(app_xiaozhi_handle_t handle, app_voice_device_apply_t apply, void *context);
app_xiaozhi_result_t app_xiaozhi_destroy(app_xiaozhi_handle_t *handle);
