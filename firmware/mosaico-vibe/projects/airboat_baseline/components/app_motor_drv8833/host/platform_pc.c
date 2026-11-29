// SPDX-License-Identifier: Apache-2.0
#include "drv8833_hal.h"

#include <stdlib.h>
#include <string.h>

typedef struct { uint16_t duty[APP_MOTOR_DRV8833_INPUT_COUNT]; bool opened; } platform_t;
static bool open(void *ctx) { ((platform_t *)ctx)->opened = true; return true; }
static bool stop(void *ctx)
{
    platform_t *s = ctx;
    memset(s->duty, 0, sizeof(s->duty));
    return true;
}
static bool write_input(void *ctx, unsigned input, uint16_t duty)
{
    platform_t *s = ctx;
    if (!s->opened || input >= APP_MOTOR_DRV8833_INPUT_COUNT ||
        (duty && s->duty[input ^ 1U])) return false;
    s->duty[input] = duty;
    return true;
}
bool drv8833_platform_create(drv8833_hal_t *hal)
{
    platform_t *s = calloc(1, sizeof(*s));
    if (!s) return false;
    *hal = (drv8833_hal_t) { .context = s, .open = open, .write = write_input,
        .stop = stop, .destroy = free };
    return true;
}
