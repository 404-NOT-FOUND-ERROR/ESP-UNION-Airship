// SPDX-License-Identifier: Apache-2.0
#include "flight_internal.h"
#include <math.h>
#include <string.h>

#define EXPRESSIVE_RATE_DPS 12.0f
#define EXPRESSIVE_RATE_GAIN 95.0f
#define EXPRESSIVE_ANGLE_DEADBAND 3.0f
#define EXPRESSIVE_RATE_DEADBAND 3.0f

void app_flight_cancel_target(app_flight_handle_t f, uint64_t now_us)
{
    if (!f) return;
    (void)flight_refresh(f,now_us);
    f->target_active=false;
    f->target_floor_us=f->last_now_us;
    f->preview_state=APP_FLIGHT_PREVIEW_STOPPED;
}

bool app_flight_set_target(app_flight_handle_t f, const app_flight_target_t *t, uint64_t now_us)
{
    if (!f) return false;
    if (!flight_refresh(f,now_us) || !t || !f->snapshot.valid ||
        (t->mode != APP_FLIGHT_RATE && t->mode != APP_FLIGHT_HEADING &&
         t->mode != APP_FLIGHT_EXPRESSIVE_HEADING) ||
        t->epoch != f->snapshot.epoch || !t->sequence || t->sequence <= f->last_sequence ||
        t->issued_us < f->target_floor_us || t->issued_us > now_us ||
        t->expires_us <= now_us || t->expires_us <= t->issued_us ||
        t->expires_us-t->issued_us > FLIGHT_MAX_LEASE_US || !isfinite(t->value) ||
        (t->mode == APP_FLIGHT_RATE && fabsf(t->value) > f->config.max_rate_dps) ||
        (t->mode != APP_FLIGHT_RATE && fabsf(t->value) > 180.0f) ||
        !isfinite(t->limit_permille) || t->limit_permille < 0.0f ||
        t->limit_permille > f->config.max_output_permille) {
        f->target_active=false;
        f->preview_state=APP_FLIGHT_PREVIEW_DATA;
        return false;
    }
    f->last_sequence=t->sequence;
    f->target=*t;
    f->target_active=true;
    f->preview_state=APP_FLIGHT_PREVIEW_READY;
    return true;
}

bool app_flight_preview(app_flight_handle_t f, uint64_t now_us, app_flight_preview_t *out)
{
    if (!f || !out) return false;
    (void)flight_refresh(f,now_us);
    *out=(app_flight_preview_t){.state=f->preview_state};
    if (!f->target_active || !f->snapshot.valid) return true;
    const app_flight_snapshot_t *s=&f->snapshot;
    out->sequence=f->target.sequence;
    out->expires_us=f->target.expires_us;
    if (!s->heading_valid || fabsf(s->roll_deg) > f->config.max_tilt_deg ||
        fabsf(s->pitch_deg) > f->config.max_tilt_deg) {
        /* A later upright sample must not revive the same target. */
        f->target_active=false;
        f->preview_state=out->state=APP_FLIGHT_PREVIEW_TILT;
        return true;
    }
    const bool expressive=f->target.mode==APP_FLIGHT_EXPRESSIVE_HEADING;
    if (f->target.mode != APP_FLIGHT_RATE) {
        out->heading_error_deg=flight_wrap(f->target.value-s->yaw_deg);
        out->desired_rate_dps=flight_clamp(out->heading_error_deg*f->config.heading_gain,
            expressive?fminf(EXPRESSIVE_RATE_DPS,f->config.max_rate_dps):f->config.max_rate_dps);
    } else out->desired_rate_dps=f->target.value;
    out->yaw_permille=flight_clamp((out->desired_rate_dps-s->yaw_rate_dps)*
        (expressive?EXPRESSIVE_RATE_GAIN:f->config.rate_gain),
                                  f->target.limit_permille);
    if(expressive && fabsf(out->heading_error_deg)<=EXPRESSIVE_ANGLE_DEADBAND &&
        fabsf(s->yaw_rate_dps)<=EXPRESSIVE_RATE_DEADBAND)out->yaw_permille=0;
    return true;
}
