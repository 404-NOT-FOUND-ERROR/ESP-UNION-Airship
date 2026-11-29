// SPDX-License-Identifier: Apache-2.0

#include "app_display.h"
#include "display_io_guard.h"

#include "bsp/esp_mosaico.h"
#include "esp_check.h"
#include "esp_log.h"
#include "sdkconfig.h"

static const char *TAG = "gsp_board";
#define DISPLAY_COLOR_QUEUE_DEPTH 2U
#define DISPLAY_OWNER_PRIORITY 6U
#define DISPLAY_DRAW_LINES 32U

esp_err_t app_display_configure_runtime(esp_gsp_config_t *config)
{
    ESP_RETURN_ON_FALSE(config != NULL, ESP_ERR_INVALID_ARG, TAG, "UI config is null");
    /* The render loop tries the shared decoder mutex without blocking. Raising
     * only the LCD task leaves its decode owner at the policy default (3), so
     * network work at priority 5 can starve both UI timers and touch dispatch. */
    ESP_RETURN_ON_FALSE(esp_gsp_config_set(config, ESP_GSP_FIELD_RENDER_TASK_PRIORITY,
        DISPLAY_OWNER_PRIORITY) == ESP_GSP_CONFIG_SET_OK, ESP_ERR_INVALID_STATE, TAG,
        "render priority override failed");
    ESP_RETURN_ON_FALSE(esp_gsp_config_set(config, ESP_GSP_FIELD_DECODE_TASK_PRIORITY,
        DISPLAY_OWNER_PRIORITY) == ESP_GSP_CONFIG_SET_OK, ESP_ERR_INVALID_STATE, TAG,
        "decode priority override failed");
    return ESP_OK;
}

static esp_err_t board_display_init(esp_display_present_target_config_t *out_target)
{
    ESP_RETURN_ON_FALSE(out_target != NULL, ESP_ERR_INVALID_ARG, TAG,
                        "present target is null");

    bsp_display_config_t config = BSP_DISPLAY_DEFAULT_CONFIG();
    /* Queue depth stays bounded independently of the 32-line compose tiles. */
    config.color_transfer_queue_depth = DISPLAY_COLOR_QUEUE_DEPTH;
    esp_lcd_panel_handle_t panel = NULL;
    ESP_RETURN_ON_ERROR(bsp_display_new(&config, &panel), TAG,
                        "initialize CO5300");
    ESP_RETURN_ON_FALSE(panel != NULL && bsp_display_get_panel_io() != NULL,
                        ESP_ERR_INVALID_STATE, TAG, "panel/io missing");
    ESP_RETURN_ON_ERROR(display_io_guard_install(panel, bsp_display_brightness_set),
                        TAG, "serialize panel commands");

    *out_target = (esp_display_present_target_config_t) {
        .hw = {
            .panel = panel,
            .io = bsp_display_get_panel_io(),
            .panel_type = ESP_DISPLAY_PRESENT_PANEL_IO,
            .input_pixel_format = ESP_DISPLAY_PRESENT_PIXEL_FORMAT_RGB565,
            .rotation = ESP_DISPLAY_PRESENT_ROTATE_0,
            .swap_bytes = true,
#if CONFIG_BSP_CO5300_ENABLE_TE
            .te_enabled = true,
            .te_sync = {
                .gpio_num = BSP_LCD_TE,
                .bus_freq_hz = BSP_LCD_PIXEL_CLOCK_HZ,
                .data_lines = BSP_LCD_DATA_WIDTH,
            },
#endif
        },
        .fb = {
            .mode = ESP_DISPLAY_PRESENT_MODE_AUTO,
        },
        .drawbuf = {
            .lines = DISPLAY_DRAW_LINES,
            .buffers = 2U,
            /* Separate compose buffers let rendering overlap the previous
             * frame transfer; paired tiles enable the public copy worker. */
            .te_compose_buffers = 2U,
            .in_psram = true,
        },
    };
    const char *te_mode = "off";
    int te_gpio = -1;
#if CONFIG_BSP_CO5300_ENABLE_TE
    te_mode = "on";
    te_gpio = BSP_LCD_TE;
#endif
    ESP_LOGI(TAG, "GSP present target %dx%d RGB565 TE=%s GPIO=%d",
             BSP_LCD_H_RES, BSP_LCD_V_RES, te_mode, te_gpio);
    return ESP_OK;
}

static esp_err_t board_touch_init(esp_lcd_touch_handle_t *out_touch)
{
    ESP_RETURN_ON_FALSE(out_touch != NULL, ESP_ERR_INVALID_ARG, TAG,
                        "touch output is null");
    const esp_err_t err = bsp_touch_new(BSP_LCD_ROTATION_DEFAULT, out_touch);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "touch unavailable (%s); continuing without it",
                 esp_err_to_name(err));
        *out_touch = NULL;
        return ESP_OK;
    }
    return ESP_OK;
}

esp_err_t app_display_init(esp_gsp_esp_lcd_config_t *out_config)
{
    ESP_RETURN_ON_FALSE(out_config != NULL, ESP_ERR_INVALID_ARG, TAG, "output is null");
    esp_gsp_esp_lcd_config_t config = ESP_GSP_ESP_LCD_CONFIG_INIT();
    /* Its owner also samples touch and submits the 150 ms motion heartbeat.
     * Run above the WebSocket client's priority 5 TLS work; motor/IMU run at
     * 8/7 so rendering cannot starve their 10/20 ms loops. */
    config.task_priority = DISPLAY_OWNER_PRIORITY;
    /* CO5300 QSPI requires both the X origin and width in multiples of 4 pixels.
     * GSP defaults to no expansion; the BSP rounder only covers LVGL. */
    config.render_alignment = (esp_display_present_render_alignment_t) {
        .x_pixels = 4,
        .width_pixels = 4,
    };
    ESP_RETURN_ON_ERROR(board_display_init(&config.display), TAG, "display initialization");
    ESP_RETURN_ON_ERROR(bsp_display_brightness_set(20), TAG, "initial brightness");
    ESP_RETURN_ON_ERROR(board_touch_init(&config.touch), TAG, "touch initialization");
    *out_config = config;
    return ESP_OK;
}

esp_err_t app_display_set_brightness(uint8_t percent)
{
    if (percent < 5U || percent > 100U) return ESP_ERR_INVALID_ARG;
    const esp_err_t result = display_io_guard_brightness(percent);
    if (result == ESP_OK) ESP_LOGI(TAG, "brightness=%u%%", (unsigned)percent);
    return result;
}
