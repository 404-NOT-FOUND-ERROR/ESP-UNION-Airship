// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "esp_err.h"
#include "lwip/ip_addr.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdatomic.h>

/* Long-lived, network-owner storage; initialize once, use from that owner only.
 * Callback fields are atomics; reuse only after poll() releases the prior handle. */
typedef struct {
    void *handle;
    atomic_bool finished;
    atomic_uint sent, replied;
    uint64_t deadline;
    int32_t error;
    bool stopping;
} app_csi_traffic_t;
typedef struct {
    uint32_t sent, replied;
    int32_t error;
    bool busy, stopping, finished;
} app_csi_traffic_view_t;

void app_csi_traffic_init(app_csi_traffic_t *s);
/* Finite IPv4 gateway ping, 1..15 seconds, 5/10/20 pps candidates only.
 * Call after CSI is enabled and indoor/static gates pass. No reconnect or mode
 * changes. Actual replies and CSI receipt require independent verification. */
esp_err_t app_csi_traffic_start(app_csi_traffic_t *s, const ip_addr_t *gateway,
    uint64_t now_ms, uint32_t duration_ms, uint32_t packets_per_second);
/* Request stop and return immediately; recv may still await its short timeout. */
void app_csi_traffic_stop(app_csi_traffic_t *s);
/* Call regularly from the owner, even after cancellation. idle only after the
 * SDK end callback and successful session deletion; retain context while busy. */
app_csi_traffic_view_t app_csi_traffic_poll(app_csi_traffic_t *s, uint64_t now_ms);
