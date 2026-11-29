// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdatomic.h>

#define APP_CSI_DIAG_PAYLOAD_MAX 512U
/* Initialize/reset only after admission closes and previous callbacks finish. */
typedef struct {
    atomic_uint callbacks, admitted, gate_closed, null_info, rx_error;
    atomic_uint empty_payload, oversize, min_length, max_length;
    atomic_uint format_zero, format_other, status_requests;
} app_csi_diag_t;

typedef struct {
    uint32_t callbacks, admitted, gate_closed, null_info, rx_error;
    uint32_t empty_payload, oversize, min_length, max_length;
    uint32_t format_zero, format_other, status_requests;
} app_csi_diag_view_t;

void app_csi_diag_init(app_csi_diag_t *s);
/* One serialized Wi-Fi callback producer; bounded atomics, no I/O.
 * format preserves raw SDK cur_bb_format; metadata errors may overlap.
 * Min/max lengths cover the lifetime of this context, not counter deltas. */
void app_csi_diag_receive(app_csi_diag_t *s, bool admitted, bool has_info,
    uint32_t rx_state, bool has_payload, int32_t length, uint32_t format);
/* An authenticated CSI status read actually processed by the application. */
void app_csi_diag_status_request(app_csi_diag_t *s);
/* Active snapshots are advisory; exact accounting requires quiescence. */
void app_csi_diag_read(const app_csi_diag_t *s, app_csi_diag_view_t *out);
/* Export context only. Zero return clears output on insufficient room. */
size_t app_csi_diag_json(const app_csi_diag_view_t *v, char *out, size_t size);
