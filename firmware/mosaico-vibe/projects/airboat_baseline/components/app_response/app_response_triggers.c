// SPDX-License-Identifier: Apache-2.0
#include "app_response_triggers.h"
#include <math.h>
#include <string.h>

#define STABLE_DOT 0.99756405f /* 4 degrees */
#define TILT_DOT 0.92718385f /* 22 degrees */
#define RETURN_DOT 0.98480775f /* 10 degrees */
#define MIN_ACCEL_G2 (0.85f * 0.85f)
#define MAX_ACCEL_G2 (1.15f * 1.15f)
#define MAX_GYRO_DPS 40.0f

static void reset_posture(app_response_triggers_t *owner)
{
    owner->have_sample = false;
    owner->stable_pending = false;
    owner->baseline_ready = false;
    owner->armed = false;
    owner->tilt_pending = false;
    owner->return_pending = false;
}

void app_response_triggers_init(app_response_triggers_t *owner, uint32_t now_ms)
{
    if (!owner) return;
    memset(owner, 0, sizeof(*owner));
    owner->idle_since_ms = now_ms;
}

void app_response_triggers_interact(app_response_triggers_t *owner, uint32_t now_ms)
{
    if (!owner) return;
    reset_posture(owner);
    owner->idle_since_ms = now_ms;
    owner->interaction_ms = now_ms;
    owner->interacted = true;
}

static float dot(const float a[3], const float b[3])
{
    return a[0]*b[0] + a[1]*b[1] + a[2]*b[2];
}

static bool normalized_sample(const app_response_posture_t *sample, float out[3])
{
    for (unsigned i = 0; i < 3; ++i) {
        if (!isfinite(sample->accel_g[i]) || !isfinite(sample->gyro_dps[i]) ||
            fabsf(sample->gyro_dps[i]) > MAX_GYRO_DPS) return false;
    }
    const float length2 = dot(sample->accel_g, sample->accel_g);
    if (length2 < MIN_ACCEL_G2 || length2 > MAX_ACCEL_G2) return false;
    const float scale = 1.0f / sqrtf(length2);
    for (unsigned i = 0; i < 3; ++i) out[i] = sample->accel_g[i] * scale;
    return true;
}

static bool posture_event(app_response_triggers_t *owner,
    const app_response_posture_t *sample, uint32_t now_ms)
{
    if (!sample || !sample->valid || sample->age_ms > APP_RESPONSE_SAMPLE_MAX_AGE_MS ||
        now_ms - (uint32_t)(sample->timestamp_us / 1000U) > APP_RESPONSE_SAMPLE_MAX_AGE_MS) {
        reset_posture(owner);
        return false;
    }
    if (owner->have_sample && sample->timestamp_us == owner->last_sample_us) return false;
    if (owner->have_sample && sample->timestamp_us < owner->last_sample_us)
        reset_posture(owner);
    else if (owner->have_sample &&
        sample->timestamp_us - owner->last_sample_us > APP_RESPONSE_HOLD_MAX_GAP_MS * 1000U) {
        /* A slow display consumer does not invalidate a still-fresh IMU owner.
         * Reconfirm the hold with new samples without moving its neutral pose. */
        owner->stable_pending = owner->tilt_pending = owner->return_pending = false;
    }
    float unit[3];
    if (!normalized_sample(sample, unit)) {
        /* Keep a known baseline through a quick hand movement, but require a
         * new hold afterwards. Invalid/stale transport data resets it above. */
        owner->stable_pending = false;
        owner->tilt_pending = owner->return_pending = false;
        owner->have_sample = true;
        owner->last_sample_us = sample->timestamp_us;
        return false;
    }
    owner->have_sample = true;
    owner->last_sample_us = sample->timestamp_us;
    const uint32_t sampled_ms = (uint32_t)(sample->timestamp_us / 1000U);
    if (!owner->baseline_ready) {
        if (!owner->stable_pending || dot(unit, owner->candidate) < STABLE_DOT) {
            memcpy(owner->candidate, unit, sizeof(unit));
            owner->stable_since_ms = sampled_ms;
            owner->stable_pending = true;
        } else if (sampled_ms - owner->stable_since_ms >= APP_RESPONSE_BASELINE_MS) {
            memcpy(owner->baseline, owner->candidate, sizeof(owner->baseline));
            owner->baseline_ready = owner->armed = true;
            owner->stable_pending = false;
        }
        return false;
    }
    const float alignment = dot(unit, owner->baseline);
    if (!owner->armed) {
        if (alignment >= RETURN_DOT) {
            if (!owner->return_pending) {
                owner->return_pending = true;
                owner->return_since_ms = sampled_ms;
            } else if (sampled_ms - owner->return_since_ms >= APP_RESPONSE_RETURN_HOLD_MS) {
                owner->armed = true;
                owner->return_pending = false;
            }
        } else owner->return_pending = false;
        return false;
    }
    if (alignment <= TILT_DOT) {
        if (!owner->tilt_pending) {
            owner->tilt_pending = true;
            owner->tilt_since_ms = sampled_ms;
        } else if (sampled_ms - owner->tilt_since_ms >= APP_RESPONSE_TILT_HOLD_MS) {
            owner->armed = owner->tilt_pending = false;
            ++owner->tilt_count;
            return true;
        }
    } else owner->tilt_pending = false;
    return false;
}

bool app_response_triggers_update(app_response_triggers_t *owner,
    const app_response_posture_t *posture, bool available, bool quiet,
    uint32_t now_ms, app_response_event_kind_t *event)
{
    if (!owner || !event) return false;
    const bool grace = owner->interacted &&
        now_ms - owner->interaction_ms < APP_RESPONSE_INTERACTION_GRACE_MS;
    if (!available || grace) {
        reset_posture(owner);
        owner->idle_since_ms = now_ms;
        return false;
    }
    if (!quiet) owner->idle_since_ms = now_ms;
    if (posture_event(owner, posture, now_ms)) {
        owner->idle_since_ms = now_ms;
        *event = APP_RESPONSE_EVENT_TILT;
        return true;
    }
    if (quiet && now_ms - owner->idle_since_ms >= APP_RESPONSE_IDLE_MS) {
        owner->idle_since_ms = now_ms;
        ++owner->idle_count;
        *event = APP_RESPONSE_EVENT_IDLE_LOOK;
        return true;
    }
    return false;
}
