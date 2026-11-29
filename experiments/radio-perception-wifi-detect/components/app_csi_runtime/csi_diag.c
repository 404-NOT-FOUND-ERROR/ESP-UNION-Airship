// SPDX-License-Identifier: Apache-2.0
#include "app_csi_diag.h"
#include <inttypes.h>
#include <limits.h>
#include <stdio.h>

_Static_assert(ATOMIC_INT_LOCK_FREE == 2 && UINT_MAX == UINT32_MAX,
    "CSI diagnostics require lock-free 32-bit unsigned atomics");

#define FIELDS(X) X(callbacks) X(admitted) X(gate_closed) X(null_info) X(rx_error) \
    X(empty_payload) X(oversize) X(min_length) X(max_length) \
    X(format_zero) X(format_other) X(status_requests)

void app_csi_diag_init(app_csi_diag_t *s)
{
    if (!s) return;
#define INIT(f) atomic_init(&s->f, 0U);
    FIELDS(INIT)
#undef INIT
}
void app_csi_diag_receive(app_csi_diag_t *s, bool admitted, bool has_info,
    uint32_t rx_state, bool has_payload, int32_t length, uint32_t format)
{
    if (!s) return;
    atomic_fetch_add_explicit(&s->callbacks,1U,memory_order_relaxed);
    if (admitted) atomic_fetch_add_explicit(&s->admitted,1U,memory_order_relaxed);
    else atomic_fetch_add_explicit(&s->gate_closed,1U,memory_order_relaxed);
    if (!has_info) {
        atomic_fetch_add_explicit(&s->null_info,1U,memory_order_relaxed);
        return;
    }
    if (rx_state) atomic_fetch_add_explicit(&s->rx_error,1U,memory_order_relaxed);
    if (!has_payload || length<=0)
        atomic_fetch_add_explicit(&s->empty_payload,1U,memory_order_relaxed);
    if (length>(int32_t)APP_CSI_DIAG_PAYLOAD_MAX)
        atomic_fetch_add_explicit(&s->oversize,1U,memory_order_relaxed);
    if (length>0) {
        const unsigned n=(unsigned)length;
        const unsigned min=atomic_load_explicit(&s->min_length,memory_order_relaxed);
        const unsigned max=atomic_load_explicit(&s->max_length,memory_order_relaxed);
        /* Wi-Fi task is the sole producer of length extrema. */
        if (!min || n<min) atomic_store_explicit(&s->min_length,n,memory_order_relaxed);
        if (n>max) atomic_store_explicit(&s->max_length,n,memory_order_relaxed);
    }
    if (format==0) atomic_fetch_add_explicit(&s->format_zero,1U,memory_order_relaxed);
    else atomic_fetch_add_explicit(&s->format_other,1U,memory_order_relaxed);
}
void app_csi_diag_status_request(app_csi_diag_t *s)
{
    if(s) atomic_fetch_add_explicit(&s->status_requests,1U,memory_order_relaxed);
}
void app_csi_diag_read(const app_csi_diag_t *s, app_csi_diag_view_t *out)
{
    if (!s || !out) return;
#define READ(f) out->f=atomic_load_explicit(&s->f,memory_order_relaxed);
    FIELDS(READ)
#undef READ
}
size_t app_csi_diag_json(const app_csi_diag_view_t *v, char *out, size_t size)
{
    if (!out || !size) return 0;
    out[0]='\0';
    if (!v) return 0;
    const int n=snprintf(out,size,"{\"schema\":\"airboat.csi.diag.v1\","
        "\"length_scope\":\"wifi-owner-lifetime\","
        "\"callbacks\":%" PRIu32 ",\"admitted\":%" PRIu32 ",\"gate_closed\":%" PRIu32
        ",\"null_info\":%" PRIu32 ",\"rx_error\":%" PRIu32
        ",\"empty_payload\":%" PRIu32 ",\"oversize\":%" PRIu32
        ",\"min_length\":%" PRIu32 ",\"max_length\":%" PRIu32
        ",\"format_zero\":%" PRIu32 ",\"format_other\":%" PRIu32
        ",\"status_requests\":%" PRIu32 "}",
        v->callbacks,v->admitted,v->gate_closed,v->null_info,v->rx_error,
        v->empty_payload,v->oversize,v->min_length,v->max_length,
        v->format_zero,v->format_other,v->status_requests);
    if (n<0 || (size_t)n>=size) {out[0]='\0'; return 0;}
    return (size_t)n;
}
