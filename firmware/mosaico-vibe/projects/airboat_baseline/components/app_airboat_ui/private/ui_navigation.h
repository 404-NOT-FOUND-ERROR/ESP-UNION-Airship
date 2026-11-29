// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "esp_gsp.h"

/* IDs are shared by the device, native observations and authored page roots. */
typedef enum {
    AIRBOAT_PAGE_HOME = 0,
    AIRBOAT_PAGE_MENU,
    AIRBOAT_PAGE_FOLLOW,
    AIRBOAT_PAGE_FLIGHT,
    AIRBOAT_PAGE_EXPRESSIONS,
    AIRBOAT_PAGE_SETTINGS,
    AIRBOAT_PAGE_SOUND_DISPLAY,
    AIRBOAT_PAGE_CONNECTION,
    AIRBOAT_PAGE_TOOLS,
    AIRBOAT_PAGE_AUDIO,
    AIRBOAT_PAGE_MOTOR_BENCH,
    AIRBOAT_PAGE_VOICE_WAKE,
    AIRBOAT_PAGE_REMOTE,
    AIRBOAT_PAGE_BODY,
    AIRBOAT_PAGE_MOTION_PROFILE,
    AIRBOAT_PAGE_PERIPHERALS,
    AIRBOAT_PAGE_COUNT,
} airboat_page_t;

#define AIRBOAT_NAVIGATION_FRAME_MS 16U
#define AIRBOAT_NAVIGATION_DURATION_MS 240U
#define AIRBOAT_SWIPE_MIN_PX 72

typedef struct {
    esp_gsp_handle_t ui; /* borrowed; single GSP owner */
    esp_gsp_component_motion_t motion;
    uint32_t started_ms;
    int32_t last_offset;
    int8_t direction;
    airboat_page_t profile_parent;
} ui_navigation_t;

void ui_navigation_init(ui_navigation_t *nav, esp_gsp_handle_t ui);
airboat_page_t ui_navigation_parent(const ui_navigation_t *nav, airboat_page_t page);
esp_gsp_err_t ui_navigation_open(ui_navigation_t *nav, airboat_page_t page, uint32_t now_ms);
esp_gsp_err_t ui_navigation_back(ui_navigation_t *nav, uint32_t now_ms);
esp_gsp_err_t ui_navigation_tick(ui_navigation_t *nav, uint32_t now_ms);
