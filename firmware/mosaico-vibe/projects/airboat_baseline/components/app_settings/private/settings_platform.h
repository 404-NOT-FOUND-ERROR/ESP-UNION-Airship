// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "app_settings.h"
typedef struct settings_os settings_os_t;
settings_os_t *settings_os_create(void);
void settings_os_lock(settings_os_t *os);
void settings_os_unlock(settings_os_t *os);
bool settings_os_start(settings_os_t *os, void (*worker)(void *), void *context);
bool settings_os_join(settings_os_t *os);
void settings_os_destroy(settings_os_t *os);
void settings_os_pause(void);
uint32_t settings_os_now(void);
bool settings_platform_load(uint8_t *volume, uint8_t *brightness, bool *wake);
bool settings_platform_save(uint8_t volume, uint8_t brightness, bool wake);
bool settings_platform_brightness(uint8_t brightness);
bool settings_platform_simulated(void);

bool settings_platform_motion_load(app_motion_profile_t *out);
bool settings_platform_motion_save(const app_motion_profile_t *profile);
