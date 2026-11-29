// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "app_person_follow.h"
#include "app_flight.h"
/* Measured full-frame S31 capture age 0.50-0.80s plus about 0.40s/frame.
 * Bound the original capture time, including inference and the next interval. */
#define APP_VISUAL_FOLLOW_FRESH_MS 1500U
typedef enum { APP_VISUAL_OFF, APP_VISUAL_ACQUIRE, APP_VISUAL_TRACK,
    APP_VISUAL_HEAD, APP_VISUAL_LOST } app_visual_follow_state_t;
typedef struct {
    app_visual_follow_state_t state;
    app_person_follow_snapshot_t target;
    uint32_t sequence,epoch,stable_frames,edge_frames,last_head_ms,head_floor_ms;
    uint32_t episode_ms;
    float reference_size,filtered_size,center_x,center_y;
    int direction,head_degrees;
    bool have_episode,head_wait;
    uint64_t generation;
} app_visual_follow_t;
typedef struct {
    bool tracking,head_request;
    int head_degrees;
    float yaw_offset_deg;
    int16_t thrust_permille;
    uint64_t generation;
    uint64_t visual_expires_us;
} app_visual_follow_output_t;
/* Zero-initialize before first start; later starts preserve monotonic generations. */
void app_visual_follow_start(app_visual_follow_t *s);
void app_visual_follow_stop(app_visual_follow_t *s);
/* Pure geometry: relative apparent size, not metres or biometric identity.
 * Caller publishes only original capture times and never renews them on tick. */
void app_visual_follow_update(app_visual_follow_t *s,uint32_t camera_epoch,uint32_t sequence,
    uint64_t captured_us,uint32_t width,uint32_t height,
    const app_person_follow_rect_t *boxes,uint8_t count,uint64_t now_us,
    app_visual_follow_output_t *out);
/* Call after the head is stationary. Only post-settle images may drive again. */
void app_visual_follow_head_settled(app_visual_follow_t *s,uint32_t now_ms);
