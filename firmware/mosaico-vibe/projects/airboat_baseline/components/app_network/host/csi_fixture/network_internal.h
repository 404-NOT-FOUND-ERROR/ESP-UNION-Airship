#pragma once
#include "app_network_csi.h"
#include "esp_wifi.h"
#include <assert.h>
#include <stdatomic.h>

#define CONFIG_ESP_WIFI_CSI_ENABLED 1
#define ESP_OK 0
#define ESP_ERR_INVALID_STATE 1
#define ESP_ERR_NO_MEM 2
#define ESP_ERR_INVALID_RESPONSE 3
#define ESP_ERR_WIFI_NOT_INIT 4
#define ESP_ERR_WIFI_NOT_STARTED 5
typedef int esp_err_t;
typedef bool *SemaphoreHandle_t;
#define pdTRUE 1
#define portMAX_DELAY 0xffffffffU
#define pdMS_TO_TICKS(x) (x)
SemaphoreHandle_t xSemaphoreCreateMutex(void);
int xSemaphoreTake(SemaphoreHandle_t, unsigned);
void xSemaphoreGive(SemaphoreHandle_t);
void vSemaphoreDelete(SemaphoreHandle_t);
void vTaskDelay(unsigned);

typedef void (*wifi_csi_cb_t)(void *, wifi_csi_info_t *);
esp_err_t esp_wifi_set_csi_rx_cb(wifi_csi_cb_t callback, void *context);
esp_err_t esp_wifi_set_csi_config(const wifi_csi_config_t *);
esp_err_t esp_wifi_get_csi_config(wifi_csi_config_t *);
esp_err_t esp_wifi_set_csi(bool);
uint32_t network_now_ms(void);

struct app_network {
    struct network_csi *csi;
    app_network_snapshot_t snapshot;
    struct { bool running; } scan;
    atomic_bool disconnected;
};
