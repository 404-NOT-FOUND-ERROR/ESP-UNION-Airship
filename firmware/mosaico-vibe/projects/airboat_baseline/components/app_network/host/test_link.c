// SPDX-License-Identifier: Apache-2.0
#include "network_internal.h"
#include <assert.h>
#include <stdio.h>

static uint32_t clock_ms, calls;
static int read_error;
static wifi_ap_record_t ap = {.bssid={1,2,3,4,5,6},.rssi=-55,.primary=6,.ftm_responder=true};
uint32_t network_now_ms(void) { return clock_ms; }
esp_err_t esp_wifi_sta_get_ap_info(wifi_ap_record_t *out) { ++calls; *out=ap; return read_error; }
static void tick(struct app_network *s, uint32_t now) { clock_ms=now; network_link_tick(s,now); }
int main(void)
{
    struct app_network s = {.snapshot={.generation=1},.started=true};
    atomic_init(&s.disconnected,false);
    tick(&s,0); assert(calls==0 && !s.snapshot.link.valid && s.snapshot.link.sequence==1);
    s.snapshot.online=true; tick(&s,1);
    assert(calls==1 && s.snapshot.link.valid && s.snapshot.link.rssi_dbm==-55);
    assert(s.snapshot.link.ftm_responder && s.snapshot.link.bssid[5]==6);
    tick(&s,500); assert(calls==1);
    tick(&s,501); assert(calls==2);
    ++s.snapshot.generation; tick(&s,502);
    assert(calls==3 && s.snapshot.link.generation==2);
    read_error=123; tick(&s,1002);
    assert(!s.snapshot.link.valid && s.snapshot.link.error==123 && !s.snapshot.link.channel);
    read_error=0; tick(&s,1502); assert(s.snapshot.link.valid);
    s.snapshot.setup_open=true; tick(&s,1503);
    assert(!s.snapshot.link.valid && calls==5 && !s.snapshot.link.bssid[0]);
    s.snapshot.setup_open=false; atomic_store(&s.disconnected,true); tick(&s,1504);
    assert(!s.snapshot.link.valid && s.snapshot.link.error==ESP_ERR_WIFI_NOT_CONNECT);
    atomic_store(&s.disconnected,false); ap.rssi=0; tick(&s,2004);
    assert(!s.snapshot.link.valid && s.snapshot.link.error==ESP_ERR_INVALID_RESPONSE);
    ap.rssi=-55;
    s.snapshot.link.read_ms=UINT32_MAX-200U; tick(&s,298);
    const uint32_t before=calls; tick(&s,299); assert(calls==before+1U);
    printf("network link: owner cadence, lifecycle invalidation, driver failures and time wrap passed; snapshot=%zu bytes\n",sizeof(s.snapshot));
}
