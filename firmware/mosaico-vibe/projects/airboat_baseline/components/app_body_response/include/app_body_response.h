// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "app_flight.h"
#include "app_response.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    APP_BODY_IDLE, APP_BODY_ACTIVE, APP_BODY_FINISHED, APP_BODY_CANCELLED,
    APP_BODY_SUPPRESSED, APP_BODY_DATA, APP_BODY_EXPIRED, APP_BODY_CLOCK,
} app_body_response_state_t;

typedef struct {
    float yaw_full_scale_deg; /**< Degrees per normalized +/-1000 intent; 0..90. */
    float max_offset_deg; /**< Bounded offset from the response's initial heading; 0..15. */
    float max_tilt_deg; /**< Roll/pitch acceptance, 0..60 degrees. */
    float limit_permille; /**< F0 preview correction cap, 0..1000. */
    uint32_t lease_us; /**< At most the existing 100ms expression lease. */
    uint32_t stale_us; /**< Maximum flight sample age; 1..100000us. */
} app_body_response_config_t;

typedef struct {
    app_body_response_state_t state;
    bool target_valid;
    uint32_t response_revision, action_epoch, voice_generation, flight_epoch;
    float anchor_deg, offset_deg; /**< Positive yaw turns right in body FRD. */
    app_flight_target_t target; /**< A candidate heading, never a motor command. */
    int16_t lift_permille, thrust_permille; /**< Signed short play pulses; same target lease. */
} app_body_response_snapshot_t;

/** Caller-owned storage. Serialize with the response owner; init once per lifetime. */
typedef struct {
    app_body_response_config_t config;
    app_body_response_snapshot_t current;
    uint64_t last_now_us, sequence;
    uint32_t frame_ms;
    bool initialized, have_time, have_scope, have_frame, blocked;
} app_body_response_t;

void app_body_response_default_config(app_body_response_config_t *config);
bool app_body_response_init(app_body_response_t *owner,
    const app_body_response_config_t *config);
/** Produce a copied candidate; false means invalid arguments (out is cleared).
 * A non-active result withdraws this source. Only its selected consumer cancels F0.
 * now_us and the response millisecond clock must share the same monotonic origin. */
bool app_body_response_update(app_body_response_t *owner, const app_response_t *response_owner,
    const app_response_snapshot_t *response, const app_companion_state_snapshot_t *companion,
    const app_flight_snapshot_t *flight, uint64_t now_us, app_body_response_snapshot_t *out);
/** End this response scope. The same revision cannot resume after cancellation. */
void app_body_response_cancel(app_body_response_t *owner);
const char *app_body_response_state_name(app_body_response_state_t state);
/* Track IDs 1..3 select the installed song scores; lift,yaw,thrust order.
 * Drive and rest phases use 3x their original duration; playback time stays real. */
bool app_body_song_sample(uint8_t track_id, uint32_t progress_ms, int16_t axis[3]);

#ifdef __cplusplus
}
#endif
