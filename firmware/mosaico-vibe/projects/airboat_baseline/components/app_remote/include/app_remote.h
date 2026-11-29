// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "app_motor_control.h"
#include "app_network.h"
#include "app_experience.h"
#include "app_activity.h"
#include "app_remote_performance.h"
#include <stddef.h>

typedef struct app_remote *app_remote_handle_t;
typedef enum { APP_REMOTE_OK, APP_REMOTE_ARGUMENT, APP_REMOTE_MEMORY, APP_REMOTE_IO,
    APP_REMOTE_TIMEOUT } app_remote_result_t;

#define APP_REMOTE_PORT 8080U
#define APP_REMOTE_FRAME_MS 50U
#define APP_REMOTE_WINDOW_MS 250U

typedef struct {
    bool open, serving, paired, ready, pending, estop, fault, timed_out, simulated;
    int32_t error;
    uint32_t epoch, sequence, accepted, rejected;
    char url[40];
    char code[7]; /**< Only local UI receives the temporary pairing code. */
    int16_t applied[3]; /**< Last successful driver plan, not measured speed. */
} app_remote_snapshot_t;

/** Boot-lifetime service borrowing control/network; starts closed with no listener. */
app_remote_result_t app_remote_create(app_motor_control_handle_t control,
    app_network_handle_t network, app_remote_handle_t *out);
/** Local UI only. Opening/reopening issues a fresh pairing session; close stops first. */
app_remote_result_t app_remote_set_open(app_remote_handle_t handle, bool open);
/** Thread-safe snapshot copy. Never includes the remote capability token. */
app_remote_result_t app_remote_read(app_remote_handle_t handle, app_remote_snapshot_t *out);
/** Single UI consumer takes authenticated scene mail; cancel replaces pending mail. */
bool app_remote_take_experience(app_remote_handle_t handle, app_experience_request_t *out);
/** UI owner publishes scene state for the paired phone; no audio/network I/O. */
void app_remote_publish_experience(app_remote_handle_t handle, const app_experience_snapshot_t *snapshot);
/** Authenticated bounded mailbox; single GSP consumer. Stop replaces queued work. */
bool app_remote_take_performance(app_remote_handle_t handle, app_remote_performance_request_t *out);
void app_remote_publish_performance(app_remote_handle_t handle, const app_remote_performance_snapshot_t *snapshot);
typedef struct {
    const char *catalog, *semantic; /* Immutable application-lifetime strings. */
    uint32_t generation, turn, revision;
    uint16_t frame, frames, listen_frame;
    uint8_t fps;
    bool active, playing, listening, mirror, loop;
    char phase[12], input[384], output[384];
} app_remote_workbench_t;
/** UI owner publishes a read-only snapshot for authenticated workbench requests. */
void app_remote_publish_workbench(app_remote_handle_t handle, const app_remote_workbench_t *snapshot);
/** Quiesce UI callers first; timeout retains the handle/resources for retry. */
app_remote_result_t app_remote_destroy(app_remote_handle_t *handle);

/** Single photo producer. NULL/0 checks availability; success with data moves
 * a malloc-compatible JPEG into the service. Failure leaves it with the caller. */
bool app_remote_offer_photo(void *handle, uint8_t *data, size_t size);
/** Activity tool callback. Holds the remote mutex only for the state change. */
bool app_remote_apply_activity(void *handle, app_activity_action_t action,
    uint32_t voice_generation, const char *note, char *reply, size_t capacity);
