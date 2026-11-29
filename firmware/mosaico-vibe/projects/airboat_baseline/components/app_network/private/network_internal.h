// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "app_network.h"
#include "network_policy.h"
#include "network_csi.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include <stdatomic.h>
struct app_network {
#if CONFIG_ESP_WIFI_CSI_ENABLED
    struct network_csi *csi;
#endif
    portMUX_TYPE snapshot_lock;
    SemaphoreHandle_t exited;
    QueueHandle_t commands;
    QueueHandle_t credentials;
    app_network_snapshot_t snapshot;
    app_network_snapshot_t published;
    network_credentials_t current;
    network_credentials_t proposed;
    wifi_config_t wifi;
    wifi_ap_record_t link_ap; /* Driver result is larger than the task-stack limit. */
    bool link_was_online;
    httpd_handle_t server;
    esp_netif_t *station;
    esp_netif_t *ap;
    esp_event_handler_instance_t wifi_handler;
    esp_event_handler_instance_t ip_handler;
    atomic_bool closing;
    atomic_bool got_ip;
    atomic_bool disconnected;
    atomic_int reason;
    atomic_uint setup_clients;
    atomic_uint setup_activity_ms;
    atomic_bool scan_requested;
    atomic_bool scan_done;
    atomic_int scan_status;
    network_scan_result_t scan;
    network_scan_result_t published_scan;
    uint32_t scan_started_ms;
    uint32_t scan_finished_ms;
    uint32_t started_ms;
    uint32_t retry_ms;
    uint32_t setup_generation;
    uint32_t online_ms;
    bool driver;
    bool initialized;
    bool started;
    atomic_bool accepting;
    bool persist_pending;
    bool sntp_owned;
    bool cleanup_ok;
    char setup_key[13]; /* Stable during this boot, including setup re-entry. */
    char nonce[33];
};
esp_err_t network_portal_start(struct app_network *s);
esp_err_t network_portal_stop(struct app_network *s);
uint32_t network_now_ms(void);
void network_scan_tick(struct app_network *s, uint32_t now);
esp_err_t network_scan_cancel(struct app_network *s, esp_err_t result);
void network_scan_read(struct app_network *s, network_scan_result_t *out);
void network_link_tick(struct app_network *s, uint32_t now);
