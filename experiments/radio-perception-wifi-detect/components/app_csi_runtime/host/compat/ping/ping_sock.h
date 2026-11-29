// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "esp_err.h"
#include "lwip/ip_addr.h"
#include <stdint.h>
typedef void *esp_ping_handle_t;
typedef struct {
    void *cb_args;
    void (*on_ping_success)(esp_ping_handle_t, void *);
    void (*on_ping_timeout)(esp_ping_handle_t, void *);
    void (*on_ping_end)(esp_ping_handle_t, void *);
} esp_ping_callbacks_t;
typedef struct {
    uint32_t count, interval_ms, timeout_ms, data_size;
    uint8_t tos, ttl;
    ip_addr_t target_addr;
    uint32_t task_stack_size, task_prio, interface;
} esp_ping_config_t;
typedef enum {ESP_PING_PROF_REQUEST,ESP_PING_PROF_REPLY} esp_ping_profile_t;
#define ESP_PING_DEFAULT_CONFIG() ((esp_ping_config_t){0})
esp_err_t esp_ping_new_session(const esp_ping_config_t *,const esp_ping_callbacks_t *,esp_ping_handle_t *);
esp_err_t esp_ping_start(esp_ping_handle_t);
esp_err_t esp_ping_stop(esp_ping_handle_t);
esp_err_t esp_ping_delete_session(esp_ping_handle_t);
esp_err_t esp_ping_get_profile(esp_ping_handle_t,esp_ping_profile_t,void *,uint32_t);
