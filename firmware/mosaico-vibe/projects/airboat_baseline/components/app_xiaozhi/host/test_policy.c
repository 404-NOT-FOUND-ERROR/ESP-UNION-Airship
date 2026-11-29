// SPDX-License-Identifier: Apache-2.0
#include "session_policy.h"
#include "network_policy.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(void)
{
    network_credentials_t c={.version=1,.ssid="Home",.password="12345678"};
    assert(network_credentials_valid(&c));
    c.password[0]='\0'; assert(network_credentials_valid(&c));
    strcpy(c.password,"short"); assert(!network_credentials_valid(&c));
    memset(c.password,'a',64); c.password[64]='\0'; assert(network_credentials_valid(&c));
    c.password[12]='z'; assert(!network_credentials_valid(&c));
    memset(c.password,'x',sizeof(c.password)); assert(!network_credentials_valid(&c));
    strcpy(c.password,"12345678"); memset(c.ssid,'s',32); c.ssid[32]='\0'; assert(network_credentials_valid(&c));
    c.ssid[32]='s'; assert(!network_credentials_valid(&c));
    c.ssid[0]='\0'; assert(!network_credentials_valid(&c));
    strcpy(c.ssid,"家中的网络"); assert(network_credentials_valid(&c));
    c.version=2; assert(!network_credentials_valid(&c));
    assert(network_retry_delay(0)==5000 && network_retry_delay(1)==10000);
    assert(network_retry_delay(2)==20000 && network_retry_delay(3)==30000 && network_retry_delay(UINT32_MAX)==30000);
    assert(!network_elapsed(0xfffffff0U,0xffffffe0U,32));
    assert(network_elapsed(0x10U,0xffffffe0U,32));
    const uint8_t ap[4]={192,168,4,1};
    uint8_t mapped[16]={0,0,0,0,0,0,0,0,0,0,0xff,0xff,192,168,4,1};
    assert(network_setup_address_matches(ap,sizeof(ap),ap));
    assert(network_setup_address_matches(mapped,sizeof(mapped),ap));
    mapped[0]=1; assert(!network_setup_address_matches(mapped,sizeof(mapped),ap));
    mapped[0]=0; mapped[15]=2; assert(!network_setup_address_matches(mapped,sizeof(mapped),ap));
    assert(!network_setup_address_matches(mapped,15U,ap));
    assert(!network_setup_address_matches(NULL,4U,ap));
    assert(!network_setup_address_matches(ap,4U,NULL));
    assert(!network_setup_expired(NETWORK_SETUP_MS-1U,0,0));
    assert(network_setup_expired(NETWORK_SETUP_MS,0,0));
    assert(!network_setup_expired(NETWORK_SETUP_MS*2U,0,1));
    assert(!network_setup_expired(NETWORK_SETUP_MS+1234U,1235U,0));
    assert(!network_setup_expired(599983U,0xfffffff0U,0));
    assert(network_setup_expired(599984U,0xfffffff0U,0));
    /* Host-side scan lists are large; allocate the fixture off the test stack. */
    network_scan_result_t *scan=calloc(1,sizeof(*scan)); assert(scan);
    network_scan_add(scan,"Home",-70,true,true);
    network_scan_add(scan,"Coffee",-30,false,true);
    network_scan_add(scan,"Home",-40,true,true);
    network_scan_add(scan,"Home",-90,true,true);
    network_scan_add(scan,"",-10,true,true);
    assert(scan->count==2U && strcmp(scan->items[0].ssid,"Coffee")==0);
    assert(strcmp(scan->items[1].ssid,"Home")==0 && scan->items[1].rssi==-40);
    network_scan_add(scan,"家里\"<Wi-Fi>",-20,true,true);
    assert(strcmp(scan->items[0].ssid,"家里\"<Wi-Fi>")==0);
    const char invalid_utf8[]={ (char)0xff, '\0' };
    network_scan_add(scan,invalid_utf8,-5,true,true);
    assert(scan->count==3U);
    const char truncated_utf8[]={ (char)0xe4, (char)0xb8, '\0' };
    network_scan_add(scan,truncated_utf8,-5,true,true);
    assert(scan->count==3U);
    for (unsigned i=0; i<50U; ++i) {
        char name[16]; snprintf(name,sizeof(name),"AP-%u",i);
        network_scan_add(scan,name,(int8_t)(-35-(int)i),true,true);
    }
    assert(scan->count==NETWORK_SCAN_LIMIT);
    for (size_t i=1; i<scan->count; ++i) assert(scan->items[i-1U].rssi>=scan->items[i].rssi);
    network_scan_add(scan,"replacement",-1,true,false);
    assert(scan->count==NETWORK_SCAN_LIMIT && !scan->items[0].supported);
    assert(strcmp(scan->items[0].ssid,"replacement")==0);
    free(scan);
    const uint32_t rates[]={8000,12000,16000,24000,48000};
    const uint32_t frames[]={10,20,40,60};
    for (unsigned r=0;r<5;++r) for (unsigned f=0;f<4;++f) assert(session_audio_supported(rates[r],frames[f],1));
    assert(!session_audio_supported(44100,60,1));
    assert(!session_audio_supported(16000,120,1));
    assert(!session_audio_supported(16000,60,2));
    assert(session_event_current(17,17) && !session_event_current(17,16) && !session_event_current(0,0));
    assert(!session_event_current(1,UINT32_MAX));
    char code[8]; assert(session_binding_code("012345",code,sizeof(code)) && strcmp(code,"012345")==0);
    assert(!session_binding_code("12345678",code,sizeof(code)) && code[0]=='\0');
    assert(!session_binding_code("123x56",code,sizeof(code)));
    assert(!session_binding_code(NULL,code,sizeof(code)));
    assert(strcmp(session_nvs_namespace("board"),"ab_board")==0);
    assert(strcmp(session_nvs_namespace("mqtt"),"ab_mqtt")==0);
    assert(strcmp(session_nvs_namespace("websocket"),"ab_ws")==0);
    assert(session_nvs_namespace("wifi")==NULL && session_nvs_namespace(NULL)==NULL);
    puts("PASS: credentials, retry, address families, connected setup lifetime, bounded scan ordering, 20 audio formats, stale epochs, binding codes, NVS isolation");
    return 0;
}
