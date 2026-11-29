// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdint.h>

uint32_t app_airboat_clock_now_ms(void);

int64_t app_airboat_clock_now_ms64(void);

/* Full monotonic clock for the IMU/flight contract. */
uint64_t app_airboat_clock_now_us(void);
