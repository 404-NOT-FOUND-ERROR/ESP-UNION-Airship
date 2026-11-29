// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define APP_TIME_DAY_MS 86400000U

typedef enum {
    APP_TIME_INVITATION, APP_TIME_COUNTDOWN, APP_TIME_ALARM, APP_TIME_COUNT
} app_time_kind_t;

typedef struct {
    uint32_t due_ms;
    int64_t due_unix_s;
    bool set;
} app_time_job_t;

/* One job of each kind, owned by the caller. No external clock or I/O. */
typedef struct { app_time_job_t job[APP_TIME_COUNT]; } app_time_t;

/* Replace one relative job, bounded to 24 hours. */
bool app_time_set_after(app_time_t *time, app_time_kind_t kind, uint32_t now_ms, uint32_t delay_ms);
/* Set the next occurrence of a local civil minute, fixed UTC offset in minutes. */
bool app_time_set_alarm(app_time_t *time, int64_t unix_s, int utc_offset_min, int hour, int minute);
bool app_time_cancel(app_time_t *time, app_time_kind_t kind);
/* Inspect without consuming; remaining is zero if due, late is time since due. */
bool app_time_read(const app_time_t *time, app_time_kind_t kind, uint32_t now_ms, int64_t unix_s,
                   uint32_t *remaining_ms, uint32_t *late_ms);
/* Consume one due job. Relative jobs use monotonic time; alarms use Unix time. */
bool app_time_take(app_time_t *time, app_time_kind_t kind, uint32_t now_ms, int64_t unix_s);
