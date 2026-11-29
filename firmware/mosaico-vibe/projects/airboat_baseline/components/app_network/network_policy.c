// SPDX-License-Identifier: Apache-2.0
#include "network_policy.h"
#include <string.h>
#include <ctype.h>
bool network_credentials_valid(const network_credentials_t *c)
{
    if (!c || c->version != 1U) return false;
    const size_t ssid = strnlen(c->ssid, sizeof(c->ssid));
    const size_t pass = strnlen(c->password, sizeof(c->password));
    if (ssid == 0U || ssid > NETWORK_SSID_BYTES || pass > NETWORK_PASSWORD_BYTES) return false;
    if (pass == 0U) return true;
    if (pass < 8U) return false;
    if (pass == 64U) {
        for (size_t i=0; i<pass; ++i) if (!isxdigit((unsigned char)c->password[i])) return false;
    }
    return true;
}
uint32_t network_retry_delay(uint32_t attempts)
{
    return attempts < 3U ? (5000U << attempts) : 30000U;
}
bool network_elapsed(uint32_t now, uint32_t start, uint32_t interval)
{
    return (uint32_t)(now - start) >= interval;
}
bool network_setup_address_matches(const uint8_t *address, size_t length, const uint8_t ipv4[4])
{
    if (!address || !ipv4) return false;
    if (length == 4U) return memcmp(address,ipv4,4U) == 0;
    static const uint8_t mapped[12]={0,0,0,0,0,0,0,0,0,0,0xff,0xff};
    return length == 16U && memcmp(address,mapped,sizeof(mapped)) == 0 &&
           memcmp(address+12U,ipv4,4U) == 0;
}
bool network_setup_expired(uint32_t now, uint32_t activity, unsigned clients)
{
    return clients == 0U && network_elapsed(now,activity,NETWORK_SETUP_MS);
}
static bool utf8_valid(const char *text, size_t length)
{
    for (size_t i=0; i<length;) {
        const uint8_t first=(uint8_t)text[i++];
        if (first<0x80U) continue;
        unsigned remaining;
        uint32_t value,minimum;
        if (first>=0xc2U && first<=0xdfU) { remaining=1; value=first&0x1fU; minimum=0x80U; }
        else if (first>=0xe0U && first<=0xefU) { remaining=2; value=first&0x0fU; minimum=0x800U; }
        else if (first>=0xf0U && first<=0xf4U) { remaining=3; value=first&0x07U; minimum=0x10000U; }
        else return false;
        if (remaining>length-i) return false;
        while (remaining--) {
            const uint8_t next=(uint8_t)text[i++];
            if ((next&0xc0U)!=0x80U) return false;
            value=(value<<6U)|(next&0x3fU);
        }
        if (value<minimum || value>0x10ffffU || (value>=0xd800U && value<=0xdfffU)) return false;
    }
    return true;
}
void network_scan_add(network_scan_result_t *result, const char *ssid, int8_t rssi,
                      bool secure, bool supported)
{
    if (!result || !ssid) return;
    const size_t length=strnlen(ssid,NETWORK_SSID_BYTES+1U);
    if (!length || length>NETWORK_SSID_BYTES || !utf8_valid(ssid,length) || result->count>NETWORK_SCAN_LIMIT) return;
    size_t old=result->count;
    for (size_t i=0; i<result->count; ++i) {
        if (strcmp(result->items[i].ssid,ssid)==0) { old=i; break; }
    }
    if (old<result->count) {
        if (result->items[old].rssi>=rssi) return;
        memmove(result->items+old,result->items+old+1U,
                (result->count-old-1U)*sizeof(result->items[0]));
        --result->count;
    }
    size_t insert=0;
    while (insert<result->count && result->items[insert].rssi>=rssi) ++insert;
    if (insert>=NETWORK_SCAN_LIMIT) return;
    if (result->count<NETWORK_SCAN_LIMIT) ++result->count;
    memmove(result->items+insert+1U,result->items+insert,
            (result->count-insert-1U)*sizeof(result->items[0]));
    network_access_point_t *item=&result->items[insert];
    memset(item,0,sizeof(*item));
    memcpy(item->ssid,ssid,length);
    item->rssi=rssi; item->secure=secure; item->supported=supported;
}
