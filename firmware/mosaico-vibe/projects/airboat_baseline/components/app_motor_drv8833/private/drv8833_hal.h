// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "app_motor_drv8833.h"

/* Instance-owned HAL. The test constructor borrows its context for fault injection. */
typedef struct {
    void *context;
    bool (*open)(void *context);
    bool (*write)(void *context, unsigned input, uint16_t permille);
    bool (*stop)(void *context);
    void (*destroy)(void *context);
} drv8833_hal_t;

bool drv8833_platform_create(drv8833_hal_t *hal);
app_motor_drv8833_result_t drv8833_create_with_hal(const drv8833_hal_t *hal,
    app_motor_drv8833_handle_t *out);
