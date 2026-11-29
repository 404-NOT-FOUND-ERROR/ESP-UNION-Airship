// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "app_audio_engine.h"
#include "app_audio_voice.h"

typedef struct app_audio_os app_audio_os_t;
app_audio_os_t *app_audio_os_create(void);
void app_audio_os_lock(app_audio_os_t *os);
void app_audio_os_unlock(app_audio_os_t *os);
bool app_audio_os_start(app_audio_os_t *os, void (*worker)(void *), void *context);
bool app_audio_os_join(app_audio_os_t *os);
void app_audio_os_destroy(app_audio_os_t *os);
/* Active I2S transfers already pace the owner; idle/settle steps must sleep. */
void app_audio_os_pause(bool io_paced);
uint32_t app_audio_os_now(void);
void app_audio_os_report(const app_audio_snapshot_t *snapshot);
void app_audio_os_report_voice(const app_audio_voice_snapshot_t *snapshot);
void *app_audio_platform_create(app_audio_io_t *io);
void app_audio_platform_destroy(void *context);
app_audio_result_t app_audio_platform_set_volume(void *context, uint8_t percent);
