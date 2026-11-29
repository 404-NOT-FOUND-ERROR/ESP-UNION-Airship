// SPDX-License-Identifier: Apache-2.0
#include "app_motion_arbiter.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define MOTION_MAX_LEASE_US 250000U
#define MOTION_MAX_STALE_US 100000U
#define MOTION_MAX_TILT_DEG 60.0f
#define MOTION_MAX_RATE_DPS 45.0f
#define MOTION_MAX_PERMILLE APP_FLIGHT_OUTPUT_MAX

typedef struct {
    uint64_t generation, sequence;
    bool blocked, have_frame;
    app_flight_target_t frame;
    int16_t lift_permille, thrust_permille;
    bool height_target_valid;
    float height_target_cm;
} source_cursor_t;

struct app_motion_arbiter {
    app_motion_config_t config;
    source_cursor_t body, follow;
    app_motion_snapshot_t current;
    uint64_t last_us, floor_us, output_sequence;
    bool have_time, pending_cancel;
};

void app_motion_default_config(app_motion_config_t *config)
{
    if (config) *config = (app_motion_config_t) {
        .lease_us = MOTION_MAX_LEASE_US, .stale_us = MOTION_MAX_STALE_US,
        .max_tilt_deg = MOTION_MAX_TILT_DEG, .max_rate_dps = MOTION_MAX_RATE_DPS,
        .limit_permille = 300.0f,
    };
}

static bool bounded(float value, float cap)
{
    return isfinite(value) && value > 0 && value <= cap;
}

bool app_motion_arbiter_create(const app_motion_config_t *config,
    app_motion_arbiter_handle_t *out)
{
    if (!out) return false;
    *out = NULL;
    if (!config || !config->lease_us || config->lease_us > MOTION_MAX_LEASE_US ||
        !config->stale_us || config->stale_us > MOTION_MAX_STALE_US ||
        !bounded(config->max_tilt_deg, MOTION_MAX_TILT_DEG) ||
        !bounded(config->max_rate_dps, MOTION_MAX_RATE_DPS) ||
        !bounded(config->limit_permille, MOTION_MAX_PERMILLE)) return false;
    app_motion_arbiter_handle_t owner = calloc(1, sizeof(*owner));
    if (!owner) return false;
    owner->config = *config;
    *out = owner;
    return true;
}

void app_motion_arbiter_destroy(app_motion_arbiter_handle_t *owner)
{
    if (owner) { free(*owner); *owner = NULL; }
}

static void withdraw(app_motion_arbiter_handle_t owner)
{
    if (owner->current.target_valid) owner->pending_cancel = true;
    owner->current.target_valid = false;
    owner->current.lift_permille = owner->current.thrust_permille = 0;
    owner->current.height_target_valid=false;owner->current.height_target_cm=0;
    owner->current.source = APP_MOTION_NONE;
    owner->current.generation = owner->current.source_sequence = 0;
    memset(&owner->current.target, 0, sizeof(owner->current.target));
}

static void block_sources(app_motion_arbiter_handle_t owner)
{
    owner->body.blocked = owner->follow.blocked = true;
}

static bool advance(app_motion_arbiter_handle_t owner, uint64_t now_us)
{
    if (owner->have_time && now_us < owner->last_us) {
        withdraw(owner);
        block_sources(owner);
        owner->current.prepared = false;
        owner->floor_us = owner->last_us;
        owner->current.state = APP_MOTION_CLOCK;
        return false;
    }
    owner->have_time = true;
    owner->last_us = now_us;
    return true;
}

bool app_motion_arbiter_prepare(app_motion_arbiter_handle_t owner,
    app_motion_mode_t mode, uint64_t now_us)
{
    if (!owner || !advance(owner, now_us)) return false;
    if ((mode != APP_MOTION_BODY_MODE && mode != APP_MOTION_FOLLOW_MODE) ||
        owner->current.emergency_stop) {
        app_motion_arbiter_stop(owner, false, now_us);
        return false;
    }
    withdraw(owner);
    block_sources(owner);
    owner->floor_us = now_us;
    owner->current.mode = mode;
    owner->current.prepared = true;
    return true;
}

void app_motion_arbiter_stop(app_motion_arbiter_handle_t owner,
    bool emergency_stop, uint64_t now_us)
{
    if (!owner) return;
    const bool clock_ok = advance(owner, now_us);
    withdraw(owner);
    block_sources(owner);
    owner->floor_us = owner->last_us;
    owner->current.prepared = false;
    owner->current.emergency_stop |= emergency_stop;
    if (clock_ok) owner->current.state = owner->current.emergency_stop ?
        APP_MOTION_ESTOP : APP_MOTION_DISARMED;
}

bool app_motion_arbiter_clear(app_motion_arbiter_handle_t owner, uint64_t now_us)
{
    if (!owner || !advance(owner, now_us)) return false;
    app_motion_arbiter_stop(owner, false, now_us);
    owner->current.emergency_stop = false;
    owner->current.state = APP_MOTION_DISARMED;
    return true;
}

static void observe(source_cursor_t *cursor, const app_motion_request_t *request)
{
    if (request->generation > cursor->generation) {
        memset(cursor, 0, sizeof(*cursor));
        cursor->generation = request->generation;
    }
    if (!request->active && request->generation == cursor->generation)
        cursor->blocked = true;
}

static bool fresh(app_motion_arbiter_handle_t owner,
    const app_flight_snapshot_t *a, uint64_t now_us)
{
    for (unsigned axis = 0; axis < 3; ++axis) {
        if (!isfinite(a->gyro_body_dps[axis]) ||
            fabsf(a->gyro_body_dps[axis]) > owner->config.max_rate_dps) return false;
    }
    return a->valid && a->state == APP_FLIGHT_READY && a->heading_valid && a->epoch &&
        a->timestamp_us <= now_us && now_us - a->timestamp_us < owner->config.stale_us &&
        isfinite(a->roll_deg) && fabsf(a->roll_deg) <= owner->config.max_tilt_deg &&
        isfinite(a->pitch_deg) && fabsf(a->pitch_deg) <= owner->config.max_tilt_deg &&
        isfinite(a->yaw_deg) && fabsf(a->yaw_deg) <= 180 &&
        isfinite(a->yaw_rate_dps) && fabsf(a->yaw_rate_dps) <= owner->config.max_rate_dps;
}

static bool same_frame(const app_flight_target_t *a, const app_flight_target_t *b)
{
    return a->mode == b->mode && a->epoch == b->epoch && a->sequence == b->sequence &&
        a->issued_us == b->issued_us && a->expires_us == b->expires_us &&
        a->value == b->value && a->limit_permille == b->limit_permille;
}

static app_motion_state_t validate(app_motion_arbiter_handle_t owner,
    source_cursor_t *cursor, const app_motion_request_t *r,
    const app_flight_snapshot_t *a, uint64_t now_us)
{
    const app_flight_target_t *t = &r->target;
    if (!r->active || !r->generation || r->generation != cursor->generation || cursor->blocked)
        return APP_MOTION_BLOCKED;
    if (r->lift_permille < -1000 || r->lift_permille > 1000 ||
        r->thrust_permille < -1000 || r->thrust_permille > 1000 ||
        (owner->current.mode != APP_MOTION_BODY_MODE && (r->lift_permille || r->height_target_valid ||
            t->mode==APP_FLIGHT_EXPRESSIVE_HEADING)) ||
        (r->height_target_valid && (!isfinite(r->height_target_cm) || fabsf(r->height_target_cm)>20000)) ||
        (cursor->have_frame && t->sequence == cursor->sequence &&
         (r->lift_permille != cursor->lift_permille || r->thrust_permille != cursor->thrust_permille ||
          r->height_target_valid!=cursor->height_target_valid ||
          (r->height_target_valid && r->height_target_cm!=cursor->height_target_cm))))
        return APP_MOTION_INVALID;
    if (t->expires_us <= now_us) return APP_MOTION_EXPIRED;
    if ((t->mode != APP_FLIGHT_RATE && t->mode != APP_FLIGHT_HEADING &&
         t->mode != APP_FLIGHT_EXPRESSIVE_HEADING) ||
        !t->sequence || t->epoch != a->epoch || t->issued_us > now_us ||
        t->issued_us < owner->floor_us || t->expires_us <= t->issued_us ||
        t->expires_us - t->issued_us > owner->config.lease_us ||
        !isfinite(t->value) || !isfinite(t->limit_permille) ||
        t->limit_permille < 0 || t->limit_permille > owner->config.limit_permille ||
        (t->mode == APP_FLIGHT_RATE && fabsf(t->value) > owner->config.max_rate_dps) ||
        (t->mode != APP_FLIGHT_RATE && fabsf(t->value) > 180) ||
        (cursor->have_frame && (t->sequence < cursor->sequence ||
            t->issued_us < cursor->frame.issued_us ||
            (t->sequence == cursor->sequence && !same_frame(t, &cursor->frame)))))
        return APP_MOTION_INVALID;
    return APP_MOTION_ACTIVE;
}

static void publish(app_motion_arbiter_handle_t owner, app_motion_snapshot_t *out,
    bool submitted)
{
    *out = owner->current;
    out->submit_target = submitted;
    out->cancel_target = owner->pending_cancel;
    owner->pending_cancel = false;
}

bool app_motion_arbiter_update(app_motion_arbiter_handle_t owner,
    const app_motion_guard_t *guard, const app_flight_snapshot_t *attitude,
    const app_motion_request_t *body, const app_motion_request_t *follow,
    uint64_t now_us, app_motion_snapshot_t *out)
{
    if (!owner) { if (out) memset(out, 0, sizeof(*out)); return false; }
    if (!out || !guard || !attitude || !body || !follow ||
        (guard->manual_source != APP_MOTION_NONE && guard->manual_source != APP_MOTION_TOUCH &&
            guard->manual_source != APP_MOTION_PHONE)) {
        app_motion_arbiter_stop(owner, guard && guard->emergency_stop, now_us);
        owner->current.state = APP_MOTION_INVALID;
        if (out) publish(owner, out, false);
        return false;
    }
    if (!advance(owner, now_us)) { publish(owner, out, false); return true; }
    observe(&owner->body, body);
    observe(&owner->follow, follow);
    if (guard->emergency_stop) app_motion_arbiter_stop(owner, true, now_us);
    if (owner->current.emergency_stop || !guard->motion_allowed || !owner->current.prepared) {
        if (!guard->motion_allowed) app_motion_arbiter_stop(owner, false, now_us);
        withdraw(owner);
        block_sources(owner);
        owner->current.state = owner->current.emergency_stop ? APP_MOTION_ESTOP : APP_MOTION_DISARMED;
    } else if (guard->manual_source != APP_MOTION_NONE || guard->pause_automatic) {
        withdraw(owner);
        block_sources(owner);
        owner->floor_us = now_us;
        owner->current.source = guard->manual_source;
        owner->current.state = guard->manual_source != APP_MOTION_NONE ? APP_MOTION_MANUAL : APP_MOTION_PAUSED;
    } else if (!fresh(owner, attitude, now_us)) {
        withdraw(owner);
        block_sources(owner);
        owner->floor_us = now_us;
        owner->current.state = APP_MOTION_DATA;
    } else if (owner->current.target_valid && owner->current.target.epoch != attitude->epoch) {
        withdraw(owner);
        block_sources(owner);
        owner->floor_us = now_us;
        owner->current.state = APP_MOTION_DATA;
    } else if (owner->current.target_valid && owner->current.target.expires_us <= now_us) {
        withdraw(owner);
        block_sources(owner);
        owner->floor_us = now_us;
        owner->current.state = APP_MOTION_EXPIRED;
    } else if (owner->pending_cancel) {
        /* Publish the old stop before accepting a new episode. F0 cancellation
         * sets its own issuance floor to this call's time. */
        block_sources(owner);
        owner->floor_us = now_us;
        owner->current.state = APP_MOTION_BLOCKED;
    } else {
        const bool following = owner->current.mode == APP_MOTION_FOLLOW_MODE;
        const app_motion_request_t *request = following ? follow : body;
        source_cursor_t *cursor = following ? &owner->follow : &owner->body;
        const app_motion_source_t source = following ? APP_MOTION_FOLLOW : APP_MOTION_BODY;
        (following ? &owner->body : &owner->follow)->blocked = true;
        const bool old_request = request->generation < cursor->generation ||
            (request->generation == cursor->generation && cursor->have_frame &&
                request->target.sequence < cursor->sequence && request->active);
        if (old_request && owner->current.target_valid && owner->current.source == source &&
            owner->current.target.expires_us > now_us) {
            owner->current.state = APP_MOTION_ACTIVE;
            publish(owner, out, false);
            return true;
        }
        owner->current.state = validate(owner, cursor, request, attitude, now_us);
        if (owner->current.state != APP_MOTION_ACTIVE) {
            withdraw(owner);
            /* A replayed older generation must not poison the newer cursor. */
            if (request->generation == cursor->generation) cursor->blocked = true;
            owner->floor_us = now_us;
        } else if (!owner->current.target_valid || owner->current.source != source ||
            owner->current.generation != request->generation ||
            owner->current.source_sequence != request->target.sequence) {
            if (owner->output_sequence == UINT64_MAX) {
                app_motion_arbiter_stop(owner, false, now_us);
                owner->current.state = APP_MOTION_SEQUENCE;
            } else {
                /* One global sequence namespace for the shared F0 estimator. */
                cursor->frame = request->target;
                cursor->lift_permille = request->lift_permille;
                cursor->thrust_permille = request->thrust_permille;
                cursor->height_target_valid=request->height_target_valid;
                cursor->height_target_cm=request->height_target_cm;
                cursor->sequence = request->target.sequence;
                cursor->have_frame = true;
                owner->current.target = request->target;
                owner->current.target.sequence = ++owner->output_sequence;
                owner->current.target_valid = true;
                owner->current.lift_permille = request->lift_permille;
                owner->current.thrust_permille = request->thrust_permille;
                owner->current.height_target_valid=request->height_target_valid;
                owner->current.height_target_cm=request->height_target_cm;
                owner->current.source = source;
                owner->current.generation = request->generation;
                owner->current.source_sequence = request->target.sequence;
                publish(owner, out, true);
                return true;
            }
        }
    }
    publish(owner, out, false);
    return true;
}

const char *app_motion_state_name(app_motion_state_t state)
{
    static const char *const names[] = {"disarmed", "active", "manual", "paused", "estop",
        "data", "expired", "blocked", "clock", "invalid", "sequence"};
    return state >= APP_MOTION_DISARMED && state <= APP_MOTION_SEQUENCE ? names[state] : "unknown";
}

const char *app_motion_source_name(app_motion_source_t source)
{
    static const char *const names[] = {"none", "body", "follow", "touch", "phone"};
    return source >= APP_MOTION_NONE && source <= APP_MOTION_PHONE ? names[source] : "unknown";
}
