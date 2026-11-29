// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define APP_WAKE_SAMPLES 512U
#define APP_WAKE_SAMPLE_RATE 16000U
typedef struct app_wake *app_wake_handle_t;

/* Single audio-owner task only. create prewarms the fixed S31 model; no I/O,
 * network, UI, or task is created. A second live model owner is rejected. */
bool app_wake_create(app_wake_handle_t *out);
/* Rebuild detector state before a new capture window. False leaves no detector;
 * the owner must not open capture and may retry in a later window. */
bool app_wake_reset(app_wake_handle_t model);
/* Exactly 512 PCM16 mono samples. Returns -1 error, 0 no match, 1 match. */
int app_wake_detect(app_wake_handle_t model, int16_t *pcm, size_t samples,
                    uint32_t *elapsed_us);
void app_wake_destroy(app_wake_handle_t *model);
