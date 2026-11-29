// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "esp_lcd_panel_ops.h"
struct esp_lcd_panel_t {
    esp_err_t (*draw_bitmap)(esp_lcd_panel_t *, int, int, int, int, const void *);
};
