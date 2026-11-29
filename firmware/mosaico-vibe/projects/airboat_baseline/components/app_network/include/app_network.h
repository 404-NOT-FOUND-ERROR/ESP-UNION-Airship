// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "app_network_link.h"

typedef struct app_network *app_network_handle_t;
typedef enum {
    APP_NETWORK_OK, APP_NETWORK_ARGUMENT, APP_NETWORK_MEMORY,
    APP_NETWORK_BUSY, APP_NETWORK_IO, APP_NETWORK_TIMEOUT
} app_network_result_t;
typedef enum {
    APP_NETWORK_IDLE, APP_NETWORK_SETUP, APP_NETWORK_CONNECTING,
    APP_NETWORK_ONLINE, APP_NETWORK_RETRY, APP_NETWORK_ERROR
} app_network_state_t;
typedef enum { APP_NETWORK_CONFIGURE, APP_NETWORK_CONNECT, APP_NETWORK_CLOSE_SETUP } app_network_action_t;
typedef struct {
    app_network_state_t state;
    int32_t error;
    uint32_t generation;
    uint32_t attempts;
    bool online;
    bool setup_open;
    bool saved;
    bool clock_ready;
    bool simulated;
    app_network_link_snapshot_t link;
    char ip[16];
    char setup_ssid[24];
    char setup_password[13]; /* Temporary WPA2 AP key; displayed only during setup. */
} app_network_snapshot_t;

/** One process-wide Wi-Fi owner, retained by main until reboot. */
app_network_result_t app_network_create(app_network_handle_t *out);
/** Bounded nonblocking request; no Wi-Fi credentials cross the UI API. */
app_network_result_t app_network_post(app_network_handle_t handle, app_network_action_t action);
app_network_result_t app_network_read(app_network_handle_t handle, app_network_snapshot_t *out);
/** Quiesce borrowers first. Timeout retains resources and handle for retry. */
app_network_result_t app_network_destroy(app_network_handle_t *handle);
