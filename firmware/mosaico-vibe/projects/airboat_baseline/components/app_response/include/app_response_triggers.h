// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "app_response.h"

#define APP_RESPONSE_BASELINE_MS 800U
#define APP_RESPONSE_TILT_HOLD_MS 200U
#define APP_RESPONSE_RETURN_HOLD_MS 300U
#define APP_RESPONSE_IDLE_MS 25000U
#define APP_RESPONSE_INTERACTION_GRACE_MS 1500U
#define APP_RESPONSE_SAMPLE_MAX_AGE_MS 100U
#define APP_RESPONSE_HOLD_MAX_GAP_MS 2000U

/** Mosaico body axes: front=-sensor Y, right=-sensor X, down=-sensor Z. */
typedef struct {
    uint64_t timestamp_us;
    uint32_t age_ms;
    float accel_g[3];
    float gyro_dps[3];
    bool valid;
} app_response_posture_t;

/** Single-owner storage; UI owns event numbering and response arbitration. */
typedef struct {
    float baseline[3];
    float candidate[3];
    uint64_t last_sample_us;
    uint32_t stable_since_ms;
    uint32_t tilt_since_ms;
    uint32_t return_since_ms;
    uint32_t idle_since_ms;
    uint32_t interaction_ms;
    uint32_t tilt_count;
    uint32_t idle_count;
    bool have_sample;
    bool stable_pending;
    bool baseline_ready;
    bool armed;
    bool tilt_pending;
    bool return_pending;
    bool interacted;
} app_response_triggers_t;

void app_response_triggers_init(app_response_triggers_t *owner, uint32_t now_ms);
/** Call on pointer-down, not on animation or response revision changes. */
void app_response_triggers_interact(app_response_triggers_t *owner, uint32_t now_ms);
/**
 * Return one proposed TILT/IDLE_LOOK. available excludes dialogue, user events,
 * previews, hidden pages and safety; quiet additionally excludes active responses.
 * A NULL/invalid posture disables tilt while idle timing continues independently.
 */
bool app_response_triggers_update(app_response_triggers_t *owner,
    const app_response_posture_t *posture, bool available, bool quiet,
    uint32_t now_ms, app_response_event_kind_t *event);
