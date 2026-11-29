// SPDX-License-Identifier: Apache-2.0
#include "network_internal.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_random.h"
#include "esp_netif_sntp.h"
#include "esp_timer.h"
#include "nvs.h"
#include "freertos/task.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static const char *TAG = "app_network";
static atomic_bool owner_taken;
uint32_t network_now_ms(void) { return (uint32_t)(esp_timer_get_time()/1000LL); }
static void event(void *context, esp_event_base_t base, int32_t id, void *data)
{
    struct app_network *s=context;
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) atomic_store(&s->got_ip, true);
    else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *d=data;
        atomic_store(&s->reason, d ? d->reason : 0);
        atomic_store(&s->disconnected, true);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) {
        const wifi_event_sta_scan_done_t *done=data;
        atomic_store(&s->scan_status,done ? (int)done->status : -1);
        atomic_store(&s->scan_done,true);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_AP_STACONNECTED) {
        atomic_fetch_add(&s->setup_clients,1U);
        atomic_store(&s->setup_activity_ms,network_now_ms());
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_AP_STADISCONNECTED) {
        /* Default Wi-Fi events are serialized by the shared event loop. */
        if (atomic_load(&s->setup_clients)) atomic_fetch_sub(&s->setup_clients,1U);
        atomic_store(&s->setup_activity_ms,network_now_ms());
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_AP_STOP) {
        atomic_store(&s->setup_clients,0U);
    }
}
static esp_err_t load(struct app_network *s)
{
    nvs_handle_t nvs=0;
    esp_err_t error=nvs_open("ab_net", NVS_READONLY, &nvs);
    if (error == ESP_ERR_NVS_NOT_FOUND) return ESP_OK;
    if (error != ESP_OK) return error;
    size_t bytes=sizeof(s->current);
    error=nvs_get_blob(nvs,"credentials",&s->current,&bytes);
    nvs_close(nvs);
    if (error == ESP_ERR_NVS_NOT_FOUND) return ESP_OK;
    if (error != ESP_OK) return error;
    if (bytes != sizeof(s->current) || !network_credentials_valid(&s->current)) return ESP_ERR_INVALID_RESPONSE;
    s->snapshot.saved=true;
    return ESP_OK;
}
static esp_err_t persist(struct app_network *s)
{
    nvs_handle_t nvs=0;
    esp_err_t error=nvs_open("ab_net",NVS_READWRITE,&nvs);
    if (error != ESP_OK) return error;
    error=nvs_set_blob(nvs,"credentials",&s->current,sizeof(s->current));
    if (error == ESP_OK) error=nvs_commit(nvs);
    nvs_close(nvs);
    return error;
}
static esp_err_t initialize(struct app_network *s)
{
    esp_err_t error=esp_netif_init();
    if (error != ESP_OK) return error;
    error=esp_event_loop_create_default();
    if (error != ESP_OK && error != ESP_ERR_INVALID_STATE) return error;
    s->station=esp_netif_create_default_wifi_sta();
    s->ap=esp_netif_create_default_wifi_ap();
    if (!s->station || !s->ap) return ESP_ERR_NO_MEM;
    /* Infrequent initialization: the driver config fits the 6 KiB owner stack. */
    wifi_init_config_t init=WIFI_INIT_CONFIG_DEFAULT();
    error=esp_wifi_init(&init);
    if (error != ESP_OK) return error;
    s->driver=true;
    if ((error=esp_wifi_set_storage(WIFI_STORAGE_RAM)) != ESP_OK ||
        (error=esp_wifi_set_mode(WIFI_MODE_STA)) != ESP_OK) return error;
    error=esp_event_handler_instance_register(WIFI_EVENT,ESP_EVENT_ANY_ID,event,s,&s->wifi_handler);
    if (error != ESP_OK) return error;
    error=esp_event_handler_instance_register(IP_EVENT,IP_EVENT_STA_GOT_IP,event,s,&s->ip_handler);
    if (error != ESP_OK) return error;
    error=load(s);
    if (error != ESP_OK) return error;
    s->initialized=true;
    ESP_LOGI(TAG,"initialized: saved=%d",s->snapshot.saved);
    return ESP_OK;
}
static esp_err_t start_radio(struct app_network *s)
{
    if (s->started) return ESP_OK;
    esp_err_t error=esp_wifi_start();
    if (error != ESP_OK) return error;
    s->started=true;
    network_csi_radio_started(s);
    /* This assistant keeps a ready voice channel. Match DeskBot's active-audio
     * policy: receive immediately instead of waiting for modem-sleep beacons. */
    error=esp_wifi_set_ps(WIFI_PS_NONE);
    if (error != ESP_OK) {
        const esp_err_t stopped=esp_wifi_stop();
        if (stopped == ESP_OK) s->started=false;
        else ESP_LOGE(TAG,"radio rollback: %s",esp_err_to_name(stopped));
        return error;
    }
    /* The pinned SDK requires a started radio for band changes. Single-band
     * targets already default to 2.4 GHz and need no band-mode call. */
#if CONFIG_SOC_WIFI_SUPPORT_5G
    error=esp_wifi_set_band_mode(WIFI_BAND_MODE_AUTO);
    if (error != ESP_OK) {
        const esp_err_t stopped=esp_wifi_stop();
        if (stopped == ESP_OK) s->started=false;
        else ESP_LOGE(TAG,"radio rollback: %s",esp_err_to_name(stopped));
        return error;
    }
#endif
    ESP_LOGI(TAG,"radio started; voice latency policy=NONE");
    return ESP_OK;
}
static esp_err_t start_station(struct app_network *s)
{
    network_csi_interrupt(s,"reconfigure");
    if (!network_credentials_valid(&s->current)) return ESP_ERR_INVALID_STATE;
    esp_err_t error=network_scan_cancel(s,ESP_ERR_INVALID_STATE);
    if (error != ESP_OK) return error;
    if (s->started) (void)esp_wifi_disconnect();
    atomic_store(&s->got_ip,false);
    atomic_store(&s->disconnected,false);
    memset(&s->wifi,0,sizeof(s->wifi));
    memcpy(s->wifi.sta.ssid,s->current.ssid,strlen(s->current.ssid));
    memcpy(s->wifi.sta.password,s->current.password,strlen(s->current.password));
    s->wifi.sta.pmf_cfg.capable=true;
    error=esp_wifi_set_config(WIFI_IF_STA,&s->wifi);
    if (error != ESP_OK) return error;
    error=start_radio(s);
    if (error != ESP_OK) return error;
    error=esp_wifi_connect();
    if (error != ESP_OK) return error;
    s->snapshot.online=false;
    s->snapshot.ip[0]='\0';
    s->snapshot.state=APP_NETWORK_CONNECTING;
    s->snapshot.error=0;
    ++s->snapshot.generation;
    ++s->snapshot.attempts;
    s->started_ms=network_now_ms();
    return ESP_OK;
}
static esp_err_t close_setup(struct app_network *s)
{
    network_csi_interrupt(s,"reconfigure");
    atomic_store(&s->accepting,false);
    esp_err_t error=network_portal_stop(s);
    if (error != ESP_OK) return error;
    error=network_scan_cancel(s,ESP_ERR_INVALID_STATE);
    if (error != ESP_OK) return error;
    error=esp_wifi_set_mode(WIFI_MODE_STA);
    if (error != ESP_OK) return error;
    s->snapshot.setup_open=false;
    memset(s->snapshot.setup_password,0,sizeof(s->snapshot.setup_password));
    memset(s->nonce,0,sizeof(s->nonce));
    if (s->snapshot.state == APP_NETWORK_SETUP) s->snapshot.state=APP_NETWORK_IDLE;
    return ESP_OK;
}
static esp_err_t open_setup(struct app_network *s)
{
    network_csi_interrupt(s,"reconfigure");
    atomic_store(&s->setup_activity_ms,network_now_ms());
    if (s->snapshot.setup_open) return ESP_OK;
    esp_err_t error=esp_wifi_set_mode(WIFI_MODE_APSTA);
    if (error != ESP_OK) return error;
    memset(&s->wifi,0,sizeof(s->wifi));
    uint8_t mac[6];
    error=esp_read_mac(mac,ESP_MAC_BASE);
    if (error != ESP_OK) return error;
    snprintf(s->snapshot.setup_ssid,sizeof(s->snapshot.setup_ssid),"AirBoat-%02X%02X",mac[4],mac[5]);
    if (!s->setup_key[0]) snprintf(s->setup_key,sizeof(s->setup_key),"%08lX%04lX",
        (unsigned long)esp_random(),(unsigned long)(esp_random()&0xffffU));
    memcpy(s->snapshot.setup_password,s->setup_key,sizeof(s->setup_key));
    for (size_t i=0; i<4; ++i) snprintf(s->nonce+i*8U,9,"%08lX",(unsigned long)esp_random());
    memcpy(s->wifi.ap.ssid,s->snapshot.setup_ssid,strlen(s->snapshot.setup_ssid));
    memcpy(s->wifi.ap.password,s->snapshot.setup_password,strlen(s->snapshot.setup_password));
    s->wifi.ap.ssid_len=strlen(s->snapshot.setup_ssid);
    s->wifi.ap.authmode=WIFI_AUTH_WPA2_PSK;
    s->wifi.ap.max_connection=2;
    s->wifi.ap.channel=1;
    error=esp_wifi_set_config(WIFI_IF_AP,&s->wifi);
    if (error != ESP_OK) return error;
    error=start_radio(s);
    if (error != ESP_OK) return error;
    error=network_portal_start(s);
    if (error != ESP_OK) return error;
    atomic_store(&s->accepting,true);
    s->snapshot.setup_open=true;
    s->snapshot.error=ESP_OK;
    s->setup_generation=s->snapshot.generation;
    if (!s->snapshot.online) s->snapshot.state=APP_NETWORK_SETUP;
    ESP_LOGI(TAG,"setup ready: AP and local HTTP server active");
    return ESP_OK;
}
static void retry(struct app_network *s, esp_err_t error)
{
    network_csi_interrupt(s,"disconnect");
    s->snapshot.online=false;
    s->snapshot.ip[0]='\0';
    s->snapshot.state=APP_NETWORK_RETRY;
    s->snapshot.error=error;
    s->retry_ms=network_now_ms();
    ESP_LOGW(TAG,"Wi-Fi retry: error=%ld attempt=%lu",(long)error,(unsigned long)s->snapshot.attempts);
}
static bool cleanup(struct app_network *s)
{
    network_csi_interrupt(s,"network-stop");
    atomic_store(&s->accepting,false);
    if (s->sntp_owned) { esp_netif_sntp_deinit(); s->sntp_owned=false; }
    bool ok=network_portal_stop(s) == ESP_OK;
    if (network_scan_cancel(s,ESP_ERR_INVALID_STATE) != ESP_OK) ok=false;
    if (s->wifi_handler) {
        if (esp_event_handler_instance_unregister(WIFI_EVENT,ESP_EVENT_ANY_ID,s->wifi_handler) != ESP_OK) ok=false;
        else s->wifi_handler=NULL;
    }
    if (s->ip_handler) {
        if (esp_event_handler_instance_unregister(IP_EVENT,IP_EVENT_STA_GOT_IP,s->ip_handler) != ESP_OK) ok=false;
        else s->ip_handler=NULL;
    }
    if (s->started) {
        if (esp_wifi_stop() != ESP_OK) ok=false;
        else s->started=false;
    }
    if (s->driver && !s->started) {
        if (esp_wifi_deinit() != ESP_OK) ok=false;
        else s->driver=false;
    }
    if (ok) {
        if (s->station) esp_netif_destroy_default_wifi(s->station);
        if (s->ap) esp_netif_destroy_default_wifi(s->ap);
        s->station=NULL; s->ap=NULL;
        s->initialized=false;
        s->snapshot.setup_open=false;
    }
    return ok;
}
static void worker(void *context)
{
    struct app_network *s=context;
    app_network_snapshot_t *p=&s->snapshot;
    esp_err_t error=initialize(s);
    if (error == ESP_OK && p->saved) error=start_station(s);
    if (error != ESP_OK) {
        p->error=error; p->state=APP_NETWORK_ERROR;
        ESP_LOGE(TAG,"initialization: %s (%ld)",esp_err_to_name(error),(long)error);
    }
    /* Hardware, NVS and HTTP calls stay outside the published-snapshot lock. */
    for (;;) {
        if (atomic_load(&s->closing)) break;
        app_network_action_t action;
        if (xQueueReceive(s->commands,&action,0) == pdTRUE) {
            error=ESP_OK;
            if (!s->initialized) error=cleanup(s) ? initialize(s) : ESP_ERR_INVALID_STATE;
            if (error == ESP_OK) {
                if (action == APP_NETWORK_CONFIGURE) error=open_setup(s);
                else if (action == APP_NETWORK_CLOSE_SETUP) error=close_setup(s);
                else error=start_station(s);
            }
            if (error != ESP_OK) {
                p->error=error; p->state=APP_NETWORK_ERROR;
                ESP_LOGE(TAG,"action=%u: %s (%ld)",(unsigned)action,esp_err_to_name(error),(long)error);
            }
        }
        if (xQueueReceive(s->credentials,&s->proposed,0) == pdTRUE) {
            s->current=s->proposed;
            memset(&s->proposed,0,sizeof(s->proposed));
            s->persist_pending=true;
            error=start_station(s);
            if (error != ESP_OK) retry(s,error);
        }
        const uint32_t now=network_now_ms();
        network_scan_tick(s,now);
        if (atomic_exchange(&s->got_ip,false)) {
            esp_netif_ip_info_t ip;
            error=esp_netif_get_ip_info(s->station,&ip);
            if (error == ESP_OK) {
                snprintf(p->ip,sizeof(p->ip),IPSTR,IP2STR(&ip.ip));
                p->online=true; p->state=APP_NETWORK_ONLINE; p->error=0;
                atomic_store(&s->disconnected,false);
                s->online_ms=now;
                if (!s->sntp_owned) {
                    const esp_sntp_config_t clock=ESP_NETIF_SNTP_DEFAULT_CONFIG_MULTIPLE(2,
                        ESP_SNTP_SERVER_LIST("ntp.aliyun.com","pool.ntp.org"));
                    const esp_err_t clock_error=esp_netif_sntp_init(&clock);
                    if (clock_error==ESP_OK) s->sntp_owned=true;
                    else p->error=clock_error;
                }
                if (s->persist_pending) {
                    error=persist(s);
                    if (error == ESP_OK) { p->saved=true; s->persist_pending=false; }
                    else p->error=error;
                }
                ESP_LOGI(TAG,"online: epoch=%lu saved=%d",(unsigned long)p->generation,p->saved);
            } else retry(s,error);
        }
        if (atomic_exchange(&s->disconnected,false) &&
            (p->online || (p->state==APP_NETWORK_CONNECTING && network_elapsed(now,s->started_ms,500U))))
            retry(s,atomic_load(&s->reason));
        if (p->state==APP_NETWORK_CONNECTING && network_elapsed(now,s->started_ms,NETWORK_CONNECT_MS)) {
            (void)esp_wifi_disconnect(); retry(s,ESP_ERR_TIMEOUT);
        }
        if (p->state==APP_NETWORK_RETRY && !s->scan.running && network_elapsed(now,s->retry_ms,
                network_retry_delay(p->attempts ? p->attempts-1U : 0U))) {
            error=start_station(s);
            if (error != ESP_OK) retry(s,error);
        }
        if (p->setup_open && ((p->online && p->generation!=s->setup_generation &&
                network_elapsed(now,s->online_ms,NETWORK_SETUP_SUCCESS_MS)) ||
                network_setup_expired(now,atomic_load(&s->setup_activity_ms),atomic_load(&s->setup_clients)))) {
            error=close_setup(s);
            if (error != ESP_OK) p->error=error;
        }
        network_link_tick(s,now);
        network_csi_tick(s);
        /* Read libc time before the bounded state-copy critical section. */
        p->clock_ready=time(NULL)>1700000000LL;
        portENTER_CRITICAL(&s->snapshot_lock);
        s->published=*p;
        s->published_scan=s->scan;
        portEXIT_CRITICAL(&s->snapshot_lock);
        vTaskDelay(pdMS_TO_TICKS(50U));
    }
    s->cleanup_ok=cleanup(s);
    xSemaphoreGive(s->exited);
    vTaskDelete(NULL);
}
app_network_result_t app_network_create(app_network_handle_t *out)
{
    if (!out || *out) return APP_NETWORK_ARGUMENT;
    if (atomic_exchange(&owner_taken,true)) return APP_NETWORK_BUSY;
    struct app_network *s=calloc(1,sizeof(*s));
    if (!s) { atomic_store(&owner_taken,false); return APP_NETWORK_MEMORY; }
    atomic_init(&s->closing,false); atomic_init(&s->got_ip,false);
    atomic_init(&s->disconnected,false); atomic_init(&s->reason,0);
    atomic_init(&s->accepting,false);
    atomic_init(&s->setup_clients,0U); atomic_init(&s->setup_activity_ms,0U);
    atomic_init(&s->scan_requested,false); atomic_init(&s->scan_done,false);
    atomic_init(&s->scan_status,0);
    s->snapshot_lock=(portMUX_TYPE)portMUX_INITIALIZER_UNLOCKED;
    s->exited=xSemaphoreCreateBinary();
    s->commands=xQueueCreate(2,sizeof(app_network_action_t));
    s->credentials=xQueueCreate(1,sizeof(network_credentials_t));
    network_csi_init(s);
    if (!s->exited || !s->commands || !s->credentials ||
        xTaskCreate(worker,"ab_wifi",6144,s,2,NULL) != pdPASS) {
        if (s->commands) vQueueDelete(s->commands);
        if (s->credentials) vQueueDelete(s->credentials);
        if (s->exited) vSemaphoreDelete(s->exited);
        network_csi_dispose(s);
        free(s); atomic_store(&owner_taken,false); return APP_NETWORK_MEMORY;
    }
    *out=s; return APP_NETWORK_OK;
}
app_network_result_t app_network_post(app_network_handle_t s,app_network_action_t action)
{
    if (!s || action>APP_NETWORK_CLOSE_SETUP || (int)action<0) return APP_NETWORK_ARGUMENT;
    if (atomic_load(&s->closing)) return APP_NETWORK_BUSY;
    return xQueueSend(s->commands,&action,0)==pdTRUE ? APP_NETWORK_OK : APP_NETWORK_BUSY;
}
app_network_result_t app_network_read(app_network_handle_t s,app_network_snapshot_t *out)
{
    if (!s || !out) return APP_NETWORK_ARGUMENT;
    portENTER_CRITICAL(&s->snapshot_lock);
    *out=s->published;
    portEXIT_CRITICAL(&s->snapshot_lock);
    return APP_NETWORK_OK;
}
app_network_result_t app_network_destroy(app_network_handle_t *handle)
{
    if (!handle) return APP_NETWORK_ARGUMENT;
    struct app_network *s=*handle;
    if (!s) return APP_NETWORK_OK;
    atomic_store(&s->closing,true);
    if (xSemaphoreTake(s->exited,pdMS_TO_TICKS(8000U)) != pdTRUE) return APP_NETWORK_TIMEOUT;
    if (!s->cleanup_ok && !cleanup(s)) { xSemaphoreGive(s->exited); return APP_NETWORK_IO; }
    network_csi_dispose(s);
    vQueueDelete(s->commands); vQueueDelete(s->credentials);
    vSemaphoreDelete(s->exited);
    memset(&s->current,0,sizeof(s->current)); free(s); *handle=NULL;
    atomic_store(&owner_taken,false); return APP_NETWORK_OK;
}
