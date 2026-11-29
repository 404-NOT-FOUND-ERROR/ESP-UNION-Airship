// SPDX-License-Identifier: Apache-2.0
#include "app_airboat_response_log.h"
#include "esp_log.h"
void app_airboat_response_log(app_response_event_kind_t event,
    const app_response_snapshot_t *response, uint32_t now_ms)
{
    ESP_LOGI("airboat_response", "event=%s result=%u recipe=%s emote=%s revision=%lu at_ms=%lu",
        event == APP_RESPONSE_EVENT_TILT ? "tilt" : "idle_look",
        (unsigned)response->event_result, app_response_recipe_name(response->recipe), response->emote,
        (unsigned long)response->revision, (unsigned long)now_ms);
}
