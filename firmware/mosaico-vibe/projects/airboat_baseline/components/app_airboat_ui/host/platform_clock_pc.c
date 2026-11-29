// SPDX-License-Identifier: Apache-2.0

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include "app_airboat_clock.h"

uint32_t app_airboat_clock_now_ms(void)
{
    return (uint32_t)GetTickCount64();
}

int64_t app_airboat_clock_now_ms64(void)
{
    return (int64_t)GetTickCount64();
}

uint64_t app_airboat_clock_now_us(void) { return (uint64_t)GetTickCount64()*1000U; }
