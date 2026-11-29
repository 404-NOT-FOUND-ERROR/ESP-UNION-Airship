// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "app_network.h"
#include <stddef.h>

typedef enum {
    APP_NETWORK_CSI_IDLE, APP_NETWORK_CSI_PENDING, APP_NETWORK_CSI_ACTIVE,
    APP_NETWORK_CSI_STOPPING, APP_NETWORK_CSI_FROZEN, APP_NETWORK_CSI_FAILED,
} app_network_csi_state_t;
typedef enum {
    APP_NETWORK_CSI_READ, APP_NETWORK_CSI_START, APP_NETWORK_CSI_MARK,
    APP_NETWORK_CSI_STOP,
} app_network_csi_action_t;
typedef struct {
    uint32_t run, count, limit, remaining_ms;
    unsigned label;
    app_network_csi_state_t state;
    int32_t error;
    const char *reason;
    bool available, exportable;
} app_network_csi_status_t;
typedef struct {
    uint64_t at_us;
    bool still, propulsion_prepared, head_driving;
} app_network_csi_evidence_t;
typedef bool (*app_network_csi_observe_t)(app_network_csi_evidence_t *out);

/* Owner invokes the observer. Unbinding is synchronous with any in-flight read. */
void app_network_csi_bind(app_network_handle_t s, app_network_csi_observe_t observe);
/* Caller supplies a monotonic clock only indirectly; label renewal uses owner time. */
bool app_network_csi_request(app_network_handle_t s, app_network_csi_action_t action,
    uint32_t run, unsigned value, app_network_csi_status_t *out);
void app_network_csi_unlabel(app_network_handle_t s);
/* Boot is the validated 32-hex pairing-service boot nonce, not the capability. */
size_t app_network_csi_chunk(app_network_handle_t s, uint32_t run, uint32_t cursor,
    const char boot[33], char *out, size_t capacity);
