// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    APP_VOICE_DEVICE_STATUS, APP_VOICE_DEVICE_VOLUME, APP_VOICE_DEVICE_BRIGHTNESS,
    APP_VOICE_DEVICE_CAMERA, APP_VOICE_DEVICE_HOME, APP_VOICE_DEVICE_WAKE,
    APP_VOICE_DEVICE_MUSIC,
    APP_VOICE_DEVICE_ACTIONS,
    APP_VOICE_DEVICE_PERFORM,
    APP_VOICE_DEVICE_FOLLOW,
} app_voice_device_operation_t;

typedef struct {
    app_voice_device_operation_t operation;
    int value; /* Absolute percent, signed step, or 0/1 depending on operation. */
    bool relative;
    uint32_t generation;
} app_voice_device_request_t;

typedef struct {
    bool ok;
    bool pending; /* Apply again on a later GSP tick before completing the tool. */
    char text[112]; /* Actual local receipt; queued operations are not completed claims. */
} app_voice_device_reply_t;

/* GSP owner only. Bounded mailbox apply; never calls back into Xiaozhi here. */
typedef app_voice_device_reply_t (*app_voice_device_apply_t)(void *, const app_voice_device_request_t *);
