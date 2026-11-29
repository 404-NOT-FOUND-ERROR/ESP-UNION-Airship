// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "esp_lcd_panel_ops.h"
#include <stdint.h>

/* Boot-owned singleton for the BSP's single panel. Install before GSP starts;
 * calls borrow the panel and brightness callback until reboot. */
esp_err_t display_io_guard_install(esp_lcd_panel_handle_t panel,
    esp_err_t (*brightness)(int percent));
esp_err_t display_io_guard_brightness(uint8_t percent);
