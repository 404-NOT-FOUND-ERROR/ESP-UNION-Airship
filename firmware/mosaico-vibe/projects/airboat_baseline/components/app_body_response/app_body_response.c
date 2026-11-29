// SPDX-License-Identifier: Apache-2.0
#include "app_body_response.h"
#include <math.h>
#include <string.h>

#define BODY_MAX_SAMPLE_AGE_US 100000U
#define BODY_MAX_OFFSET_DEG 15.0f
#define BODY_MAX_TILT_DEG 60.0f
#define BODY_MAX_CORRECTION APP_FLIGHT_OUTPUT_MAX

void app_body_response_default_config(app_body_response_config_t *config)
{
    if (!config) return;
    *config = (app_body_response_config_t){
        .yaw_full_scale_deg = 30.0f, .max_offset_deg = 15.0f,
        .max_tilt_deg = BODY_MAX_TILT_DEG, .limit_permille = 150.0f,
        .lease_us = APP_EXPRESSION_INTENT_TTL_MS * 1000U,
        .stale_us = BODY_MAX_SAMPLE_AGE_US,
    };
}

bool app_body_response_init(app_body_response_t *owner,
    const app_body_response_config_t *config)
{
    if (!owner) return false;
    memset(owner, 0, sizeof(*owner));
    if (!config || !isfinite(config->yaw_full_scale_deg) ||
        config->yaw_full_scale_deg <= 0 || config->yaw_full_scale_deg > 90 ||
        !isfinite(config->max_offset_deg) || config->max_offset_deg <= 0 ||
        config->max_offset_deg > BODY_MAX_OFFSET_DEG ||
        !isfinite(config->max_tilt_deg) || config->max_tilt_deg <= 0 ||
        config->max_tilt_deg > BODY_MAX_TILT_DEG ||
        !isfinite(config->limit_permille) || config->limit_permille <= 0 ||
        config->limit_permille > BODY_MAX_CORRECTION || !config->lease_us ||
        config->lease_us > APP_EXPRESSION_INTENT_TTL_MS * 1000U ||
        !config->stale_us || config->stale_us > BODY_MAX_SAMPLE_AGE_US) return false;
    owner->config = *config;
    owner->initialized = true;
    return true;
}

static void withdraw(app_body_response_t *owner, app_body_response_state_t state)
{
    owner->current.state = state;
    owner->current.target_valid = false;
    owner->current.offset_deg = 0;
    owner->current.lift_permille = owner->current.thrust_permille = 0;
    memset(&owner->current.target, 0, sizeof(owner->current.target));
    owner->blocked = true;
}

void app_body_response_cancel(app_body_response_t *owner)
{
    if (owner && owner->initialized) withdraw(owner, APP_BODY_CANCELLED);
}

static bool same_scope(const app_body_response_t *owner, const app_response_snapshot_t *response)
{
    return owner->have_scope && owner->current.response_revision == response->revision &&
        owner->current.action_epoch == response->action_epoch &&
        owner->current.voice_generation == response->voice_generation;
}

static float wrap_heading(float heading)
{
    if (heading > 180.0f) heading -= 360.0f;
    if (heading < -180.0f) heading += 360.0f;
    return heading;
}

static bool fresh_flight(const app_body_response_t *owner,
    const app_flight_snapshot_t *flight, uint64_t now_us)
{
    return flight->valid && flight->state == APP_FLIGHT_READY && flight->heading_valid &&
        flight->epoch && flight->timestamp_us <= now_us &&
        now_us - flight->timestamp_us < owner->config.stale_us &&
        isfinite(flight->yaw_deg) && fabsf(flight->yaw_deg) <= 180.0f &&
        isfinite(flight->roll_deg) && fabsf(flight->roll_deg) <= owner->config.max_tilt_deg &&
        isfinite(flight->pitch_deg) && fabsf(flight->pitch_deg) <= owner->config.max_tilt_deg;
}

bool app_body_response_update(app_body_response_t *owner, const app_response_t *response_owner,
    const app_response_snapshot_t *response, const app_companion_state_snapshot_t *companion,
    const app_flight_snapshot_t *flight, uint64_t now_us, app_body_response_snapshot_t *out)
{
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    if (!owner || !owner->initialized) return false;
    if (!response_owner || !response || !companion || !flight) {
        withdraw(owner, APP_BODY_DATA);
        return false;
    }
    const bool changed = !same_scope(owner, response);
    if (owner->have_time && now_us < owner->last_now_us) {
        withdraw(owner, APP_BODY_CLOCK);
        *out = owner->current;
        return true;
    }
    owner->have_time = true;
    owner->last_now_us = now_us;
    if (changed && owner->have_scope) {
        const uint32_t distance = response->revision - owner->current.response_revision;
        if (!distance || distance >= UINT32_C(0x80000000)) {
            withdraw(owner, APP_BODY_SUPPRESSED);
            *out = owner->current;
            return true;
        }
    }
    if (changed) {
        owner->current = (app_body_response_snapshot_t){
            .response_revision = response->revision, .action_epoch = response->action_epoch,
            .voice_generation = response->voice_generation, .flight_epoch = flight->epoch,
        };
        owner->have_scope = true;
        owner->have_frame = false;
        owner->blocked = false;
    }
    if (owner->blocked) { *out = owner->current; return true; }

    if (owner->have_frame && now_us >= owner->current.target.expires_us) {
        withdraw(owner, APP_BODY_EXPIRED);
        *out = owner->current;
        return true;
    }

    const uint32_t now_ms = (uint32_t)(now_us / 1000U);
    app_expression_motion_intent_t intent;
    if (response->contract_version != APP_RESPONSE_CONTRACT_VERSION ||
        !app_response_read_motion(response_owner, response, companion, now_ms, &intent) ||
        !((response->priority==APP_RESPONSE_PRIORITY_DIALOGUE &&
           (response->gesture==APP_RESPONSE_GESTURE_LOOK || response->gesture==APP_RESPONSE_GESTURE_TAIL_WAG ||
            response->gesture==APP_RESPONSE_GESTURE_SWAY || response->gesture==APP_RESPONSE_GESTURE_SETTLE) &&
           (response->expression.clip==APP_EXPRESSION_CLIP_IDLE_LOOK ||
            response->expression.clip==APP_EXPRESSION_CLIP_IDLE_SWAY ||
            response->expression.clip==APP_EXPRESSION_CLIP_SOFT_SETTLE)) ||
          (response->gesture == APP_RESPONSE_GESTURE_LOOK &&
           (response->expression.clip == APP_EXPRESSION_CLIP_LOOK_AROUND ||
            (response->recipe == APP_RESPONSE_IDLE_LOOK &&
             response->expression.clip == APP_EXPRESSION_CLIP_IDLE_LOOK))) ||
          (response->gesture == APP_RESPONSE_GESTURE_TAIL_WAG &&
           (response->expression.clip == APP_EXPRESSION_CLIP_TAIL_WAG ||
            (response->recipe == APP_RESPONSE_IDLE_LOOK &&
             response->expression.clip == APP_EXPRESSION_CLIP_IDLE_SWAY))))) {
        const bool finished = response->duration_ms &&
            now_ms - response->started_at_ms >= response->duration_ms;
        withdraw(owner, finished ? APP_BODY_FINISHED :
            response->gesture == APP_RESPONSE_GESTURE_NONE ? APP_BODY_IDLE : APP_BODY_SUPPRESSED);
        *out = owner->current;
        return true;
    }
    if (!fresh_flight(owner, flight, now_us) ||
        (!changed && owner->current.flight_epoch != flight->epoch)) {
        withdraw(owner, APP_BODY_DATA);
        *out = owner->current;
        return true;
    }
    if (changed && response->expression.elapsed_ms >= APP_EXPRESSION_INTENT_TTL_MS) {
        withdraw(owner, APP_BODY_SUPPRESSED);
        *out = owner->current;
        return true;
    }
    if (changed) owner->current.anchor_deg = flight->yaw_deg;
    if (owner->have_frame && owner->frame_ms == response->expression.sampled_at_ms) {
        *out = owner->current;
        return true;
    }
    /* Reconstruct the original frame instant across uint32 millisecond wrap.
     * Reading a late frame never awards a new full lease. */
    const uint64_t age_us = (uint64_t)(now_ms - response->expression.sampled_at_ms) * 1000U +
        now_us % 1000U;
    if (age_us > now_us || owner->sequence == UINT64_MAX) {
        withdraw(owner, APP_BODY_DATA);
        *out = owner->current;
        return true;
    }
    const uint64_t issued_us = now_us - age_us;
    const uint32_t frame_lease = response->expression.valid_for_ms * 1000U;
    uint64_t expires_us = issued_us + (frame_lease < owner->config.lease_us ?
        frame_lease : owner->config.lease_us);
    const uint64_t data_expires = flight->timestamp_us + owner->config.stale_us;
    if (expires_us > data_expires) expires_us = data_expires;
    if (expires_us <= now_us) {
        withdraw(owner, APP_BODY_EXPIRED);
        *out = owner->current;
        return true;
    }
    float offset = (float)intent.axis[1] * owner->config.yaw_full_scale_deg / 1000.0f;
    offset = fmaxf(-owner->config.max_offset_deg, fminf(owner->config.max_offset_deg, offset));
    owner->current.offset_deg = offset;
    owner->current.target = (app_flight_target_t){
        .mode = APP_FLIGHT_HEADING, .epoch = flight->epoch, .sequence = ++owner->sequence,
        .issued_us = issued_us, .expires_us = expires_us,
        .value = wrap_heading(owner->current.anchor_deg + offset),
        /* A zero play frame must release yaw too: holding the anchor here
         * would keep M1 driving throughout the intended reversal pause. */
        .limit_permille = (response->expression.clip == APP_EXPRESSION_CLIP_IDLE_LOOK ||
            response->expression.clip == APP_EXPRESSION_CLIP_IDLE_SWAY) &&
            !intent.axis[0] && !intent.axis[1] && !intent.axis[2] ?
            0.0f : owner->config.limit_permille,
    };
    owner->current.target_valid = true;
    owner->current.lift_permille = intent.axis[0];
    owner->current.thrust_permille = intent.axis[2];
    owner->current.state = APP_BODY_ACTIVE;
    owner->frame_ms = response->expression.sampled_at_ms;
    owner->have_frame = true;
    *out = owner->current;
    return true;
}

const char *app_body_response_state_name(app_body_response_state_t state)
{
    static const char *const names[] = {
        "idle", "active", "finished", "cancelled", "suppressed", "data", "expired", "clock",
    };
    return state >= APP_BODY_IDLE && state <= APP_BODY_CLOCK ? names[state] : "unknown";
}

bool app_body_song_sample(uint8_t id, uint32_t progress_ms, int16_t axis[3])
{
    if (!axis) return false;
    axis[0]=axis[1]=axis[2]=0;
    if (id<1U || id>3U) return false;
    /* Keep the music clock intact. Only propeller-on windows grow; the pauses
     * between them remain exactly as long as in the original choreography. */
    const uint32_t period=id==1U ? progress_ms%11900U :
        id==2U ? progress_ms%16000U : progress_ms%17700U;
    if (id==1U) {
        if (period<2550U) { axis[1]=240; axis[2]=170; }
        else if (period>=4900U && period<7450U) { axis[1]=-240; axis[0]=140; }
    } else if (id==2U) {
        if (period<3000U) axis[0]=260;
        else if (period>=5800U && period<8800U) axis[2]=280;
        else if (period>=11600U && period<14600U) axis[1]=220;
    } else {
        if (period<2850U) axis[0]=310;
        else if (period>=5800U && period<8650U) axis[2]=330;
        else if (period>=11700U && period<14550U) axis[1]=260;
    }
    return true;
}
