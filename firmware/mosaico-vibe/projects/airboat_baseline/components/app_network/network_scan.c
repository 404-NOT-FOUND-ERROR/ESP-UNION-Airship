// SPDX-License-Identifier: Apache-2.0
#include "network_internal.h"
#include "esp_log.h"
#include <stdlib.h>

static const char *TAG="app_network";
#define NETWORK_SCAN_RECORDS 64U

static bool personal_network(wifi_auth_mode_t mode)
{
    switch (mode) {
    case WIFI_AUTH_OPEN:
    case WIFI_AUTH_WPA_PSK:
    case WIFI_AUTH_WPA2_PSK:
    case WIFI_AUTH_WPA_WPA2_PSK:
    case WIFI_AUTH_WPA3_PSK:
    case WIFI_AUTH_WPA2_WPA3_PSK:
        return true;
    default:
        return false;
    }
}

static void finish(struct app_network *s, esp_err_t error)
{
    s->scan.running=false;
    s->scan.error=error;
    s->scan_finished_ms=network_now_ms();
    ++s->scan.generation;
    ESP_LOGI(TAG,"scan complete: networks=%u error=%s",(unsigned)s->scan.count,esp_err_to_name(error));
}

esp_err_t network_scan_cancel(struct app_network *s, esp_err_t result)
{
    atomic_store(&s->scan_requested,false);
    if (!s->scan.running) return ESP_OK;
    esp_err_t error=esp_wifi_scan_stop();
    if (error != ESP_OK) return error;
    error=esp_wifi_clear_ap_list();
    if (error != ESP_OK) return error;
    atomic_store(&s->scan_done,false);
    finish(s,result);
    return ESP_OK;
}

static void collect(struct app_network *s)
{
    if (atomic_load(&s->scan_status) != 0) {
        const esp_err_t error=esp_wifi_clear_ap_list();
        finish(s,error == ESP_OK ? ESP_FAIL : error);
        return;
    }
    /* Scans are user-initiated and infrequent; keep the driver records off stack. */
    wifi_ap_record_t *records=calloc(NETWORK_SCAN_RECORDS,sizeof(*records));
    if (!records) {
        const esp_err_t error=esp_wifi_clear_ap_list();
        finish(s,error == ESP_OK ? ESP_ERR_NO_MEM : error);
        return;
    }
    uint16_t count=NETWORK_SCAN_RECORDS;
    const esp_err_t error=esp_wifi_scan_get_ap_records(&count,records);
    if (error == ESP_OK) {
        s->scan.count=0;
        for (uint16_t i=0; i<count; ++i) {
            if (records[i].primary>14U) continue;
            records[i].ssid[NETWORK_SSID_BYTES]='\0';
            network_scan_add(&s->scan,(const char *)records[i].ssid,records[i].rssi,
                records[i].authmode != WIFI_AUTH_OPEN,personal_network(records[i].authmode));
        }
    } else {
        const esp_err_t cleared=esp_wifi_clear_ap_list();
        if (cleared != ESP_OK) ESP_LOGW(TAG,"scan release: %s",esp_err_to_name(cleared));
    }
    free(records);
    finish(s,error);
}

void network_scan_tick(struct app_network *s, uint32_t now)
{
    if (atomic_exchange(&s->scan_done,false) && s->scan.running) collect(s);
    if (s->scan.running && network_elapsed(now,s->scan_started_ms,NETWORK_SCAN_TIMEOUT_MS)) {
        const esp_err_t error=network_scan_cancel(s,ESP_ERR_TIMEOUT);
        if (error != ESP_OK) {
            s->scan.error=error;
            return;
        }
    }
    if (!atomic_exchange(&s->scan_requested,false)) return;
    if (s->scan.running || !s->snapshot.setup_open) return;
    if (s->scan.generation && !network_elapsed(now,s->scan_finished_ms,NETWORK_SCAN_INTERVAL_MS)) {
        atomic_store(&s->scan_requested,true);
        return;
    }
    if (s->snapshot.state==APP_NETWORK_CONNECTING) {
        finish(s,ESP_ERR_WIFI_STATE);
        return;
    }
    /* Default active scan returns to the home channel between channels. */
    const esp_err_t error=esp_wifi_scan_start(NULL,false);
    if (error != ESP_OK) { finish(s,error); return; }
    s->scan.running=true; s->scan.error=ESP_OK; s->scan_started_ms=now;
    ESP_LOGI(TAG,"scan started");
}

void network_scan_read(struct app_network *s, network_scan_result_t *out)
{
    portENTER_CRITICAL(&s->snapshot_lock);
    *out=s->published_scan;
    portEXIT_CRITICAL(&s->snapshot_lock);
}
