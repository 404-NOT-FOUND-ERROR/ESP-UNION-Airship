// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdint.h>

typedef enum { APP_VOICE_WALK, APP_VOICE_TIMER, APP_VOICE_ALARM } app_voice_time_kind_t;
typedef enum { APP_VOICE_TIME_SET, APP_VOICE_TIME_CANCEL, APP_VOICE_TIME_READ } app_voice_time_action_t;
typedef enum {
    APP_VOICE_TIME_OK, APP_VOICE_TIME_EMPTY, APP_VOICE_TIME_CLOCK, APP_VOICE_TIME_UNAVAILABLE
} app_voice_time_result_t;
typedef struct {
    app_voice_time_kind_t kind;
    app_voice_time_action_t action;
    uint32_t seconds;
    int hour, minute;
} app_voice_time_request_t;
typedef struct {
    app_voice_time_result_t result;
    uint32_t seconds;
} app_voice_time_reply_t;
typedef app_voice_time_reply_t (*app_voice_time_apply_t)(void *context,
    const app_voice_time_request_t *request);
