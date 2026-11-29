// SPDX-License-Identifier: Apache-2.0
#include "display_io_guard.h"
#include "esp_lcd_panel_interface.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

/* SPI's per-device bus acquisition does not serialize two tasks using the
 * same device. Guard the entire window/colour submission against brightness,
 * including the driver's reuse of queued transaction descriptors. The ISR
 * only completes transfers and never takes this task mutex. */
static struct {
    esp_lcd_panel_handle_t panel;
    esp_err_t (*draw)(esp_lcd_panel_t *, int, int, int, int, const void *);
    esp_err_t (*brightness)(int);
    StaticSemaphore_t storage;
    SemaphoreHandle_t mutex;
} guard;

static esp_err_t guarded_draw(esp_lcd_panel_t *panel, int x0, int y0,
    int x1, int y1, const void *pixels)
{
    if (panel != guard.panel || !guard.mutex) return ESP_ERR_INVALID_STATE;
    if (xSemaphoreTake(guard.mutex, portMAX_DELAY) != pdTRUE) return ESP_ERR_TIMEOUT;
    const esp_err_t result = guard.draw(panel, x0, y0, x1, y1, pixels);
    xSemaphoreGive(guard.mutex);
    return result;
}

esp_err_t display_io_guard_install(esp_lcd_panel_handle_t panel,
    esp_err_t (*brightness)(int percent))
{
    if (!panel || !panel->draw_bitmap || !brightness) return ESP_ERR_INVALID_ARG;
    if (guard.panel) return ESP_ERR_INVALID_STATE;
    guard.mutex = xSemaphoreCreateMutexStatic(&guard.storage);
    if (!guard.mutex) return ESP_ERR_NO_MEM;
    guard.panel = panel;
    guard.draw = panel->draw_bitmap;
    guard.brightness = brightness;
    panel->draw_bitmap = guarded_draw;
    return ESP_OK;
}

esp_err_t display_io_guard_brightness(uint8_t percent)
{
    if (!guard.mutex) return ESP_ERR_INVALID_STATE;
    /* Settings retries pending values on its own worker. Never wait for an
     * arbitrary number of animated frames to finish before giving it back. */
    if (xSemaphoreTake(guard.mutex, pdMS_TO_TICKS(20)) != pdTRUE) return ESP_ERR_TIMEOUT;
    const esp_err_t result = guard.brightness(percent);
    xSemaphoreGive(guard.mutex);
    return result;
}
