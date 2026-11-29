// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "app_time.h"

typedef enum {
    APP_EXPERIENCE_IDLE, APP_EXPERIENCE_SCHEDULED, APP_EXPERIENCE_PENDING,
    APP_EXPERIENCE_ACTIVE, APP_EXPERIENCE_COMPLETE, APP_EXPERIENCE_CANCELLED,
    APP_EXPERIENCE_EXPIRED, APP_EXPERIENCE_FAILED
} app_experience_phase_t;
typedef enum { APP_EXPERIENCE_INVITE, APP_EXPERIENCE_SCHEDULE, APP_EXPERIENCE_CANCEL } app_experience_action_t;
typedef struct { app_experience_action_t action; uint32_t sequence, delay_ms; } app_experience_request_t;
typedef struct {
    app_experience_phase_t phase;
    uint32_t epoch, revision, remaining_ms, voice_generation;
} app_experience_snapshot_t;
/* Single caller owns state. No hardware, audio, network, allocation or wall clock. */
typedef struct {
    app_experience_snapshot_t view;
    app_time_t time;
    uint32_t sequence, since_ms, ended_ms;
    bool has_sequence, has_ended, pending_booking;
} app_experience_t;
void app_experience_init(app_experience_t *s);
bool app_experience_request(app_experience_t *s, const app_experience_request_t *request, uint32_t now);
/** Set or replace a confirmed booking, including while a dialogue is active. */
bool app_experience_book(app_experience_t *s, uint32_t delay_ms, uint32_t now);
bool app_experience_cancel_booking(app_experience_t *s);
/** True once an invitation may be submitted. Caller marks dispatch after admission. */
bool app_experience_tick(app_experience_t *s, bool available, uint32_t now);
void app_experience_dispatched(app_experience_t *s, uint32_t generation);
void app_experience_finish(app_experience_t *s, bool failed, uint32_t now);
