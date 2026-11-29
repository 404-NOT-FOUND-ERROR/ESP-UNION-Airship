#pragma once
#include "host_runtime.h"
#define HTTP_EVENT_ON_DATA 1
#define HTTP_METHOD_POST 2
#define ESP_ERR_HTTP_EAGAIN 0x7007
typedef struct host_http *esp_http_client_handle_t;
typedef struct { int event_id, data_len; void *user_data; const char *data; } esp_http_client_event_t;
typedef struct {
    const char *url;
    int method, timeout_ms, buffer_size, buffer_size_tx;
    bool is_async;
    esp_err_t (*event_handler)(esp_http_client_event_t *);
    void *user_data;
    esp_err_t (*crt_bundle_attach)(void *);
} esp_http_client_config_t;
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *config);
esp_err_t esp_http_client_set_header(esp_http_client_handle_t client, const char *key, const char *value);
esp_err_t esp_http_client_set_post_field(esp_http_client_handle_t client, const char *body, int size);
esp_err_t esp_http_client_perform(esp_http_client_handle_t client);
int esp_http_client_get_status_code(esp_http_client_handle_t client);
esp_err_t esp_http_client_cleanup(esp_http_client_handle_t client);
