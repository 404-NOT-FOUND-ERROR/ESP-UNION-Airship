// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "app_flight.h"

#ifdef __cplusplus
extern "C" {
#endif

#define APP_MOTION_PROFILE_VERSION 3U
#define APP_MOTION_PROFILE_BYTES 32U

/* Mounts describe the fixed main unit, not the moving camera. */
typedef enum {
    APP_MOUNT_SCREEN_UP_USB_FORWARD,
    APP_MOUNT_SCREEN_UP_USB_RIGHT,
    APP_MOUNT_SCREEN_FORWARD_USB_DOWN,
    APP_MOUNT_SCREEN_FORWARD_USB_UP,
    APP_MOUNT_COUNT,
} app_motion_mount_t;

typedef struct {
    uint8_t mount;
    bool calibrated; /* Explicit installation acceptance; defaults false. */
    int16_t yaw_mix[3]; /* Physical M1..M3 per +yaw. Zero excludes yaw; M2/M3 allow play pulses. */
    uint16_t minimum[3], limit[3]; /* Permille, 0 <= minimum <= limit <= 1000. */
    uint8_t follow_camera; /* 0 unconfirmed, 1 toward bow, 2 toward stern. */
    uint8_t follow_head; /* 0 unconfirmed, 1 positive PWM offset looks up, 2 negative. */
    int8_t neutral_roll_deg, neutral_pitch_deg; /* Accepted balanced mount; whole degrees. */
} app_motion_profile_t;

void app_motion_profile_default(app_motion_profile_t *out);
bool app_motion_profile_valid(const app_motion_profile_t *profile);
bool app_motion_profile_ready(const app_motion_profile_t *profile);
/* Explicit accepted-install migration only; fill zero directions, preserve known ones. */
bool app_motion_profile_adopt_follow(app_motion_profile_t *,uint8_t camera,uint8_t head);
/* Accepted three-motor hull only: preserve M1 yaw, mount, neutral and nonzero
 * caps; M2 is vertical and M3 fore/aft, rather than extra yaw motors. */
bool app_motion_profile_adopt_airframe(app_motion_profile_t *);
void app_motion_profile_flight(const app_motion_profile_t *profile, app_flight_config_t *out);
/* Fixed little-endian representation with version, length and CRC32; no struct padding. */
bool app_motion_profile_encode(const app_motion_profile_t *profile, uint8_t out[APP_MOTION_PROFILE_BYTES]);
bool app_motion_profile_decode(const uint8_t data[APP_MOTION_PROFILE_BYTES], app_motion_profile_t *out);

#ifdef __cplusplus
}
#endif
