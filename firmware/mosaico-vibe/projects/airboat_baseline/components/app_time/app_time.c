// SPDX-License-Identifier: Apache-2.0
#include "app_time.h"

#define DAY_S 86400LL
#define MAX_UTC_OFFSET_MIN (14 * 60)

static bool valid_kind(app_time_kind_t kind) { return (unsigned)kind < APP_TIME_COUNT; }

bool app_time_set_after(app_time_t *time, app_time_kind_t kind, uint32_t now_ms, uint32_t delay_ms)
{
    if (!time || !valid_kind(kind) || kind == APP_TIME_ALARM || !delay_ms || delay_ms > APP_TIME_DAY_MS)
        return false;
    time->job[kind] = (app_time_job_t){.set = true, .due_ms = now_ms + delay_ms};
    return true;
}

bool app_time_set_alarm(app_time_t *time, int64_t unix_s, int utc_offset_min, int hour, int minute)
{
    if (!time || unix_s < DAY_S || unix_s > INT64_MAX - 2 * DAY_S ||
        utc_offset_min < -MAX_UTC_OFFSET_MIN || utc_offset_min > MAX_UTC_OFFSET_MIN ||
        hour < 0 || hour > 23 || minute < 0 || minute > 59) return false;
    const int64_t offset = utc_offset_min * 60LL;
    const int64_t local = unix_s + offset;
    int64_t due = local - local % DAY_S + hour * 3600LL + minute * 60LL - offset;
    if (due <= unix_s) due += DAY_S;
    time->job[APP_TIME_ALARM] = (app_time_job_t){.set = true, .due_unix_s = due};
    return true;
}

bool app_time_cancel(app_time_t *time, app_time_kind_t kind)
{
    if (!time || !valid_kind(kind) || !time->job[kind].set) return false;
    time->job[kind] = (app_time_job_t){0};
    return true;
}

static uint32_t saturating_ms(uint64_t seconds)
{
    return seconds > UINT32_MAX / 1000U ? UINT32_MAX : (uint32_t)(seconds * 1000U);
}

bool app_time_read(const app_time_t *time, app_time_kind_t kind, uint32_t now_ms, int64_t unix_s,
                   uint32_t *remaining_ms, uint32_t *late_ms)
{
    if (!time || !valid_kind(kind) || !time->job[kind].set || !remaining_ms || !late_ms) return false;
    const app_time_job_t *job = &time->job[kind];
    *remaining_ms = *late_ms = 0U;
    if (kind == APP_TIME_ALARM) {
        if (unix_s < DAY_S) return false;
        if (unix_s < job->due_unix_s)
            *remaining_ms = saturating_ms((uint64_t)(job->due_unix_s - unix_s));
        else
            *late_ms = saturating_ms((uint64_t)(unix_s - job->due_unix_s));
    } else {
        const uint32_t after_due = now_ms - job->due_ms;
        if (after_due <= UINT32_MAX / 2U) *late_ms = after_due;
        else *remaining_ms = job->due_ms - now_ms;
    }
    return true;
}

bool app_time_take(app_time_t *time, app_time_kind_t kind, uint32_t now_ms, int64_t unix_s)
{
    uint32_t remaining, late;
    return app_time_read(time, kind, now_ms, unix_s, &remaining, &late) && remaining == 0U &&
        app_time_cancel(time, kind);
}
