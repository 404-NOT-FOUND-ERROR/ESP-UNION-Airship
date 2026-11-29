// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "esp_err.h"
#include "esp_gsp_esp_lcd.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Initialize the BSP display and optional touch; fill non-NULL out_config.
 * Call once at boot before GSP; hardware ownership and timing: ../README.md.
 * Returns ESP_OK or an initialization error; output unchanged on failure. */
esp_err_t app_display_init(esp_gsp_esp_lcd_config_t *out_config);
/** Apply render/decode scheduling together, before starting the GSP runtime. */
esp_err_t app_display_configure_runtime(esp_gsp_config_t *config);
/** Settings owner calls after init, 5..100 percent. */
esp_err_t app_display_set_brightness(uint8_t percent);

#ifdef __cplusplus
}
#endif
