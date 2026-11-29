// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    APP_REMOTE_PERFORM_STOP, APP_REMOTE_PERFORM_PREPARE,
    APP_REMOTE_PERFORM_LOOK, APP_REMOTE_PERFORM_SWAY, APP_REMOTE_PERFORM_FACE,
    APP_REMOTE_PERFORM_CLEAR,
    APP_REMOTE_PERFORM_CANCEL, /* Withdraw a finite phone episode, retain action mode. */
    APP_REMOTE_PERFORM_HEAD_LEFT, APP_REMOTE_PERFORM_HEAD_CENTER, APP_REMOTE_PERFORM_HEAD_RIGHT,
    APP_REMOTE_PERFORM_FOLLOW, APP_REMOTE_PERFORM_UNFOLLOW,
    APP_REMOTE_PERFORM_CAMERA_BOW, APP_REMOTE_PERFORM_CAMERA_STERN,
    APP_REMOTE_PERFORM_HEAD_UP_POSITIVE, APP_REMOTE_PERFORM_HEAD_UP_NEGATIVE,
    APP_REMOTE_PERFORM_BUBBLE, APP_REMOTE_PERFORM_PEEK
} app_remote_performance_action_t;
typedef enum {
    APP_REMOTE_PERFORM_OK, APP_REMOTE_PERFORM_BUSY, APP_REMOTE_PERFORM_STALE,
    APP_REMOTE_PERFORM_INSTALL, APP_REMOTE_PERFORM_POSE, APP_REMOTE_PERFORM_NEEDS_PREPARE,
    APP_REMOTE_PERFORM_STOPPED, APP_REMOTE_PERFORM_STARTING,
    APP_REMOTE_PERFORM_HEAD_MOVING
} app_remote_performance_result_t;
typedef struct {
    app_remote_performance_action_t action;
    uint32_t sequence, issued_ms;
    char emote[24];
} app_remote_performance_request_t;
typedef struct {
    uint32_t sequence;
    app_remote_performance_result_t result;
    bool available, prepared, active, owned;
    bool head_available, head_busy, head_offset;
    bool attitude_valid, altitude_valid;
    float yaw_deg, altitude_cm;
    uint8_t follow_phase,follow_camera,follow_head,follow_issue;
} app_remote_performance_snapshot_t;
