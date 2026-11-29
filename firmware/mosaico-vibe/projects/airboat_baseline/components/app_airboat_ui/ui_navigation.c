// SPDX-License-Identifier: Apache-2.0
#include "ui_navigation.h"
#include "ui_layout.h"
#include "bundle_gsp.h"

/* Application pages are siblings. One owner moves only the current pair,
 * avoiding nested gesture capture and additional full-screen snapshots. */
static const gsp_component_key_t page_keys[AIRBOAT_PAGE_COUNT] = {
    GSP_AIRBOAT_OBJ_KEY_HOME_PAGE, GSP_AIRBOAT_OBJ_KEY_MENU_PAGE,
    GSP_AIRBOAT_OBJ_KEY_FOLLOW_LAYER, GSP_AIRBOAT_OBJ_KEY_FLIGHT_LAYER,
    GSP_AIRBOAT_OBJ_KEY_EXPRESSION_LAYER, GSP_AIRBOAT_OBJ_KEY_SETTINGS_HUB,
    GSP_AIRBOAT_OBJ_KEY_SETTINGS_LAYER, GSP_AIRBOAT_OBJ_KEY_LINK_LAYER,
    GSP_AIRBOAT_OBJ_KEY_TOOLS_LAYER, GSP_AIRBOAT_OBJ_KEY_AUDIO_LAYER,
    GSP_AIRBOAT_OBJ_KEY_BENCH_LAYER,
    GSP_AIRBOAT_OBJ_KEY_WAKE_LAYER,
    GSP_AIRBOAT_OBJ_KEY_REMOTE_LAYER,
    GSP_AIRBOAT_OBJ_KEY_BODY_LAYER, GSP_AIRBOAT_OBJ_KEY_PROFILE_LAYER,
    GSP_AIRBOAT_OBJ_KEY_PERIPH_LAYER,
};

static const airboat_page_t parents[AIRBOAT_PAGE_COUNT] = {
    AIRBOAT_PAGE_HOME, AIRBOAT_PAGE_HOME,
    AIRBOAT_PAGE_MENU, AIRBOAT_PAGE_BODY, AIRBOAT_PAGE_MENU, AIRBOAT_PAGE_MENU,
    AIRBOAT_PAGE_SETTINGS, AIRBOAT_PAGE_SETTINGS, AIRBOAT_PAGE_SETTINGS,
    AIRBOAT_PAGE_TOOLS,
    AIRBOAT_PAGE_TOOLS,
    AIRBOAT_PAGE_SETTINGS,
    AIRBOAT_PAGE_BODY,
    AIRBOAT_PAGE_MENU, AIRBOAT_PAGE_BODY, AIRBOAT_PAGE_TOOLS,
};

static unsigned depth(const ui_navigation_t *nav, airboat_page_t page)
{
    unsigned result = 0U;
    while (page != AIRBOAT_PAGE_HOME) { page = ui_navigation_parent(nav,page); ++result; }
    return result;
}

void ui_navigation_init(ui_navigation_t *nav, esp_gsp_handle_t ui)
{
    *nav = (ui_navigation_t) {.ui = ui,.profile_parent=AIRBOAT_PAGE_BODY};
}

airboat_page_t ui_navigation_parent(const ui_navigation_t *nav, airboat_page_t page)
{
    if (page==AIRBOAT_PAGE_MOTION_PROFILE && nav) return nav->profile_parent;
    return page < AIRBOAT_PAGE_COUNT ? parents[page] : AIRBOAT_PAGE_HOME;
}

esp_gsp_err_t ui_navigation_open(ui_navigation_t *nav, airboat_page_t page, uint32_t now_ms)
{
    if (!nav || !nav->ui || page >= AIRBOAT_PAGE_COUNT) return ESP_GSP_ERR_INVALID_ARG;
    if (nav->motion.settling || page == nav->motion.value) return ESP_GSP_OK;
    if (page==AIRBOAT_PAGE_MOTION_PROFILE)
        nav->profile_parent=nav->motion.value==AIRBOAT_PAGE_TOOLS ? AIRBOAT_PAGE_TOOLS : AIRBOAT_PAGE_BODY;
    nav->direction = depth(nav,page) > depth(nav,(airboat_page_t)nav->motion.value) ? 1 : -1;
    esp_gsp_err_t err = esp_gsp_component_set_position(nav->ui, page_keys[page],
        nav->direction * (int32_t)AIRBOAT_SCREEN_SIDE, 0);
    if (err != ESP_GSP_OK) return err;
    err = esp_gsp_component_set_visible(nav->ui, page_keys[page], true);
    if (err != ESP_GSP_OK) return err;
    nav->started_ms = now_ms;
    nav->last_offset = 0;
    nav->motion.target = (uint16_t)page;
    nav->motion.settling = true;
    return ESP_GSP_OK;
}

esp_gsp_err_t ui_navigation_back(ui_navigation_t *nav, uint32_t now_ms)
{
    if (!nav) return ESP_GSP_ERR_INVALID_ARG;
    return ui_navigation_open(nav, ui_navigation_parent(nav,(airboat_page_t)nav->motion.value), now_ms);
}

esp_gsp_err_t ui_navigation_tick(ui_navigation_t *nav, uint32_t now_ms)
{
    if (!nav || !nav->ui) return ESP_GSP_ERR_INVALID_ARG;
    if (!nav->motion.settling) return ESP_GSP_OK;
    const uint32_t elapsed = now_ms - nav->started_ms;
    const uint32_t duration = AIRBOAT_NAVIGATION_DURATION_MS;
    /* Fixed-point cubic ease-out: small, deterministic and wrap-safe. */
    const uint32_t remaining = elapsed < duration ? duration - elapsed : 0U;
    const int32_t offset = (int32_t)(AIRBOAT_SCREEN_SIDE -
        (uint64_t)AIRBOAT_SCREEN_SIDE * remaining * remaining * remaining /
        ((uint64_t)duration * duration * duration));
    if (offset == nav->last_offset && elapsed < duration) return ESP_GSP_OK;
    esp_gsp_err_t err = esp_gsp_component_set_position(nav->ui, page_keys[nav->motion.value],
        -nav->direction * offset, 0);
    if (err != ESP_GSP_OK) return err;
    err = esp_gsp_component_set_position(nav->ui, page_keys[nav->motion.target],
        nav->direction * ((int32_t)AIRBOAT_SCREEN_SIDE - offset), 0);
    if (err != ESP_GSP_OK) return err;
    nav->last_offset = offset;
    if (elapsed >= duration) {
        err = esp_gsp_component_set_visible(nav->ui, page_keys[nav->motion.value], false);
        if (err != ESP_GSP_OK) return err;
        nav->motion.value = nav->motion.target;
        nav->motion.settling = false;
    }
    return ESP_GSP_OK;
}
