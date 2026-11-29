// SPDX-License-Identifier: Apache-2.0
#include "session_policy.h"
#include <string.h>
bool session_audio_supported(uint32_t rate,uint32_t ms,uint32_t channels)
{
    return channels==1U && (rate==8000U || rate==12000U || rate==16000U || rate==24000U || rate==48000U) &&
        (ms==10U || ms==20U || ms==40U || ms==60U);
}
bool session_event_current(uint32_t current,uint32_t event) { return current!=0U && current==event; }
bool session_binding_code(const char *source,char *out,uint32_t capacity)
{
    if (!out || capacity==0U) return false;
    out[0]='\0';
    if (!source) return false;
    const size_t length=strlen(source);
    if (length==0U || length>=capacity) return false;
    for (size_t i=0; i<length; ++i) if (source[i]<'0' || source[i]>'9') return false;
    memcpy(out,source,length+1U); return true;
}
const char *session_nvs_namespace(const char *upstream)
{
    if (!upstream) return NULL;
    if (strcmp(upstream,"board")==0) return "ab_board";
    if (strcmp(upstream,"mqtt")==0) return "ab_mqtt";
    if (strcmp(upstream,"websocket")==0) return "ab_ws";
    return NULL;
}
