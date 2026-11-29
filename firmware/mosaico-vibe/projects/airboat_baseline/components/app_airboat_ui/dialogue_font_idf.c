// SPDX-License-Identifier: Apache-2.0
#include "app_airboat_ui.h"
#include "gsp/gsp_font_catalog.h"

/* Immutable link resources; the UI keeps them until display shutdown. */
extern const unsigned char dialogue_font_start[] asm("_binary_airboat_dialogue_fonts_start");
extern const unsigned char dialogue_font_end[] asm("_binary_airboat_dialogue_fonts_end");

esp_gsp_err_t app_airboat_ui_configure_font(esp_gsp_config_t *config,gsp_font_catalog_t **out)
{
    if (!config || !out || *out) return ESP_GSP_ERR_INVALID_ARG;
    const gsp_err_t result=gsp_font_catalog_create(dialogue_font_start,
        (size_t)(dialogue_font_end-dialogue_font_start),true,out);
    if (result!=GSP_OK) return (esp_gsp_err_t)result;
    config->font_catalog=*out;
    return ESP_GSP_OK;
}

void app_airboat_ui_release_font(gsp_font_catalog_t *font) { gsp_font_catalog_destroy(font); }
