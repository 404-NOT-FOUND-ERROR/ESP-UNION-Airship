// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define APP_ACTIVITY_NOTE_BYTES 144U

typedef enum {
    APP_ACTIVITY_START,
    APP_ACTIVITY_NOTE,
    APP_ACTIVITY_FINISH,
} app_activity_action_t;

/** Returns factual tool feedback in reply. The owner copies the note before returning. */
typedef bool (*app_activity_apply_t)(void *context, app_activity_action_t action,
    uint32_t voice_generation, const char *note, char *reply, size_t capacity);
