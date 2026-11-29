// SPDX-License-Identifier: Apache-2.0
/* Host-only boundary double; network_link.c itself is compiled unchanged. */
#pragma once
#include "app_network.h"
#include <stdatomic.h>

typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_WIFI_NOT_CONNECT 1
#define ESP_ERR_INVALID_RESPONSE 2
typedef struct { uint8_t bssid[6]; int8_t rssi; uint8_t primary; bool ftm_responder; } wifi_ap_record_t;
struct app_network {
    app_network_snapshot_t snapshot;
    wifi_ap_record_t link_ap;
    bool link_was_online, started;
    atomic_bool disconnected;
};
uint32_t network_now_ms(void);
esp_err_t esp_wifi_sta_get_ap_info(wifi_ap_record_t *out);
void network_link_tick(struct app_network *s, uint32_t now);
