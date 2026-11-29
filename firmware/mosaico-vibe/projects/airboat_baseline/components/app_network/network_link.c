// SPDX-License-Identifier: Apache-2.0
#include "network_internal.h"
#include <string.h>

void network_link_tick(struct app_network *s, uint32_t now)
{
    app_network_link_snapshot_t *p = &s->snapshot.link;
    const bool online = s->snapshot.online && !s->snapshot.setup_open && s->started;
    if (p->sequence && p->generation == s->snapshot.generation &&
        online == s->link_was_online &&
        (uint32_t)(now - p->read_ms) < APP_NETWORK_LINK_INTERVAL_MS) return;
    s->link_was_online = online;
    if (++p->sequence == 0U) ++p->sequence;
    p->generation = s->snapshot.generation;
    p->read_ms = now;
    p->valid = false;
    p->rssi_dbm = 0; p->channel = 0; p->ftm_responder = false;
    memset(p->bssid, 0, sizeof(p->bssid));
    p->error = online ? esp_wifi_sta_get_ap_info(&s->link_ap) : ESP_ERR_WIFI_NOT_CONNECT;
    p->read_ms = network_now_ms();
    if (atomic_load(&s->disconnected)) p->error = ESP_ERR_WIFI_NOT_CONNECT;
    if (p->error != ESP_OK) return;
    if (s->link_ap.rssi >= 0 || s->link_ap.rssi < -127 || !s->link_ap.primary) {
        p->error = ESP_ERR_INVALID_RESPONSE; return;
    }
    memcpy(p->bssid, s->link_ap.bssid, sizeof(p->bssid));
    p->rssi_dbm = s->link_ap.rssi;
    p->channel = s->link_ap.primary;
    p->ftm_responder = s->link_ap.ftm_responder;
    p->valid = true;
}
