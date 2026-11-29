// SPDX-License-Identifier: Apache-2.0
#include "app_csi_traffic.h"
#include "ping/ping_sock.h"
#include <limits.h>
#include <string.h>

_Static_assert(ATOMIC_BOOL_LOCK_FREE==2 && ATOMIC_INT_LOCK_FREE==2,
    "ping callback state must be lock-free");
#define TRAFFIC_STACK_BYTES 4096U
#define TRAFFIC_TIMEOUT_MS 50U
static void ended(esp_ping_handle_t handle, void *arg)
{
    app_csi_traffic_t *s=arg;
    uint32_t sent=0,replied=0;
    const esp_err_t a=esp_ping_get_profile(handle,ESP_PING_PROF_REQUEST,&sent,sizeof(sent));
    const esp_err_t b=esp_ping_get_profile(handle,ESP_PING_PROF_REPLY,&replied,sizeof(replied));
    atomic_store_explicit(&s->sent,a==ESP_OK ? sent : 0,memory_order_relaxed);
    atomic_store_explicit(&s->replied,b==ESP_OK ? replied : 0,memory_order_relaxed);
    /* Last access to caller context in this callback. */
    atomic_store_explicit(&s->finished,true,memory_order_release);
}
void app_csi_traffic_init(app_csi_traffic_t *s)
{
    if (!s) return;
    memset(s,0,sizeof(*s));
    atomic_init(&s->finished,false); atomic_init(&s->sent,0U); atomic_init(&s->replied,0U);
}
esp_err_t app_csi_traffic_start(app_csi_traffic_t *s, const ip_addr_t *gateway,
    uint64_t now, uint32_t duration, uint32_t rate)
{
    if (!s || !gateway || !IP_IS_V4(gateway) || ip_addr_isany(gateway) ||
        !duration || duration>15000U || (rate!=5 && rate!=10 && rate!=20) ||
        UINT64_MAX-now<duration) return ESP_ERR_INVALID_ARG;
    if (s->handle) return ESP_ERR_INVALID_STATE;
    atomic_store(&s->finished,false); atomic_store(&s->sent,0U); atomic_store(&s->replied,0U);
    s->error=ESP_OK; s->stopping=false; s->deadline=now+duration;
    esp_ping_config_t config=ESP_PING_DEFAULT_CONFIG();
    config.target_addr=*gateway; config.interval_ms=1000U/rate;
    config.timeout_ms=TRAFFIC_TIMEOUT_MS; config.data_size=16U;
    config.count=(duration*rate+999U)/1000U;
    config.task_stack_size=TRAFFIC_STACK_BYTES; config.task_prio=1;
    const esp_ping_callbacks_t callbacks={.cb_args=s,.on_ping_end=ended};
    esp_err_t error=esp_ping_new_session(&config,&callbacks,&s->handle);
    if (error!=ESP_OK) {s->handle=NULL; s->error=error; return error;}
    error=esp_ping_start(s->handle);
    if (error!=ESP_OK) {
        /* No start was accepted, so no end callback is expected. */
        s->error=error;
        if (esp_ping_delete_session(s->handle)==ESP_OK) s->handle=NULL;
        else {s->stopping=true; atomic_store(&s->finished,true);}
    }
    return error;
}
void app_csi_traffic_stop(app_csi_traffic_t *s)
{
    if (!s || !s->handle || s->stopping) return;
    const esp_err_t error=esp_ping_stop(s->handle);
    if (error==ESP_OK) s->stopping=true;
    else s->error=error; /* A later owner tick retries. */
}
app_csi_traffic_view_t app_csi_traffic_poll(app_csi_traffic_t *s, uint64_t now)
{
    if (!s) return (app_csi_traffic_view_t){.error=ESP_ERR_INVALID_ARG};
    if (s->handle && now>=s->deadline) app_csi_traffic_stop(s);
    const bool finished=atomic_load_explicit(&s->finished,memory_order_acquire);
    if (s->handle && finished) {
        const esp_err_t error=esp_ping_delete_session(s->handle);
        if (error==ESP_OK) {s->handle=NULL; s->stopping=false;}
        else s->error=error;
    }
    return (app_csi_traffic_view_t){.sent=atomic_load(&s->sent),.replied=atomic_load(&s->replied),
        .error=s->error,.busy=s->handle!=NULL,.stopping=s->stopping,.finished=finished};
}
