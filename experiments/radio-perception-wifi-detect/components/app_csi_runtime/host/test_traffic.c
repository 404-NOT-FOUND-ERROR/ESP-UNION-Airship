// SPDX-License-Identifier: Apache-2.0
#include "app_csi_traffic.h"
#include "ping/ping_sock.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static esp_ping_config_t config;
static esp_ping_callbacks_t callbacks;
static unsigned creates,stops,deletes;
static bool fail_create,fail_start,fail_stop,fail_delete,ended;
static uint32_t sent,replied;
static const ip_addr_t gateway={.addr=0x01020304U};
esp_err_t esp_ping_new_session(const esp_ping_config_t *c,const esp_ping_callbacks_t *cb,void **out)
{
    ++creates;
    if (fail_create) return ESP_FAIL;
    config=*c; callbacks=*cb; *out=(void *)&callbacks; ended=false; return ESP_OK;
}
esp_err_t esp_ping_start(void *h) {assert(h); return fail_start ? ESP_FAIL : ESP_OK;}
esp_err_t esp_ping_stop(void *h)
{
    assert(h); ++stops; return fail_stop ? ESP_FAIL : ESP_OK;
}
esp_err_t esp_ping_delete_session(void *h)
{
    assert(h); ++deletes; return fail_delete ? ESP_FAIL : ESP_OK;
}
esp_err_t esp_ping_get_profile(void *h,esp_ping_profile_t p,void *out,uint32_t n)
{
    assert(h && n==sizeof(uint32_t));
    memcpy(out,p==ESP_PING_PROF_REQUEST ? &sent : &replied,n); return ESP_OK;
}
static void finish(uint32_t n,uint32_t ok)
{
    sent=n; replied=ok; ended=true; callbacks.on_ping_end(&callbacks,callbacks.cb_args);
}
int main(void)
{
    app_csi_traffic_t s; app_csi_traffic_init(&s);
    assert(!app_csi_traffic_poll(&s,0).busy && !creates);
    assert(app_csi_traffic_start(&s,&gateway,0,0,20)==ESP_ERR_INVALID_ARG);
    assert(app_csi_traffic_start(&s,&gateway,0,15001,20)==ESP_ERR_INVALID_ARG);
    assert(app_csi_traffic_start(&s,&gateway,0,15000,100)==ESP_ERR_INVALID_ARG);
    ip_addr_t bad={0};
    assert(app_csi_traffic_start(&s,&bad,0,1000,20)==ESP_ERR_INVALID_ARG);
    bad=gateway; bad.type=6;
    assert(app_csi_traffic_start(&s,&bad,0,1000,20)==ESP_ERR_INVALID_ARG);
    fail_create=true;
    assert(app_csi_traffic_start(&s,&gateway,0,15000,20)==ESP_FAIL && !s.handle);
    fail_create=false;
    assert(app_csi_traffic_start(&s,&gateway,0,15000,20)==ESP_OK);
    assert(config.count==300 && config.interval_ms==50 && config.timeout_ms==50);
    assert(config.task_prio==1 && config.task_stack_size==4096);
    assert(app_csi_traffic_start(&s,&gateway,0,15000,20)==ESP_ERR_INVALID_STATE);
    assert(app_csi_traffic_poll(&s,14999).busy && !stops);
    assert(app_csi_traffic_poll(&s,15000).stopping && stops==1 && !deletes);
    assert(app_csi_traffic_poll(&s,16000).busy && stops==1);
    finish(25,23);
    fail_delete=true;
    assert(app_csi_traffic_poll(&s,16001).busy);
    fail_delete=false;
    app_csi_traffic_view_t v=app_csi_traffic_poll(&s,16002);
    assert(!v.busy && v.finished && v.sent==25 && v.replied==23);
    assert(app_csi_traffic_start(&s,&gateway,17000,1000,5)==ESP_OK);
    fail_stop=true; app_csi_traffic_stop(&s); assert(!s.stopping);
    fail_stop=false; app_csi_traffic_stop(&s); assert(s.stopping);
    finish(1,0); assert(!app_csi_traffic_poll(&s,17050).busy);
    fail_start=true; fail_delete=true;
    assert(app_csi_traffic_start(&s,&gateway,18000,1000,10)==ESP_FAIL);
    assert(app_csi_traffic_poll(&s,18001).busy);
    fail_delete=false;
    assert(!app_csi_traffic_poll(&s,18002).busy);
    fail_start=false;
    assert(app_csi_traffic_start(&s,&gateway,19000,1000,10)==ESP_OK);
    finish(10,10);
    assert(!app_csi_traffic_poll(&s,19500).busy && ended);
    puts("PASS finite traffic: parameter bounds, cancellation, delayed ack, SDK failures and reuse");
}
