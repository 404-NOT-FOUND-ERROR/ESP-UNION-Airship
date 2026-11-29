// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define NETWORK_SSID_BYTES 32U
#define NETWORK_PASSWORD_BYTES 64U
#define NETWORK_CONNECT_MS 25000U
#define NETWORK_SETUP_MS 600000U
#define NETWORK_SETUP_SUCCESS_MS 5000U
#define NETWORK_SCAN_LIMIT 24U
#define NETWORK_SCAN_TIMEOUT_MS 10000U
#define NETWORK_SCAN_INTERVAL_MS 3000U
typedef struct {
    uint32_t version;
    char ssid[NETWORK_SSID_BYTES + 1U];
    char password[NETWORK_PASSWORD_BYTES + 1U];
} network_credentials_t;
typedef struct {
    char ssid[NETWORK_SSID_BYTES + 1U];
    int8_t rssi;
    bool secure;
    bool supported;
} network_access_point_t;
typedef struct {
    uint32_t generation;
    int32_t error;
    size_t count;
    bool running;
    network_access_point_t items[NETWORK_SCAN_LIMIT];
} network_scan_result_t;
bool network_credentials_valid(const network_credentials_t *credentials);
uint32_t network_retry_delay(uint32_t attempts);
bool network_elapsed(uint32_t now, uint32_t start, uint32_t interval);
/* Address bytes are in network order; only IPv4 or IPv4-mapped IPv6 match. */
bool network_setup_address_matches(const uint8_t *address, size_t length, const uint8_t ipv4[4]);
bool network_setup_expired(uint32_t now, uint32_t activity, unsigned clients);
/* Keep the strongest unique SSIDs in descending signal order. */
void network_scan_add(network_scan_result_t *result, const char *ssid, int8_t rssi,
                      bool secure, bool supported);
