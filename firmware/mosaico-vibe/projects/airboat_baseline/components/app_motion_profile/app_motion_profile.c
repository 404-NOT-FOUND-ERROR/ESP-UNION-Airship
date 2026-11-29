// SPDX-License-Identifier: Apache-2.0
#include "app_motion_profile.h"
#include <string.h>

void app_motion_profile_default(app_motion_profile_t *p)
{
    if (!p) return;
    memset(p, 0, sizeof(*p));
    for (unsigned i=0; i<3; ++i) p->limit[i]=300;
}

bool app_motion_profile_valid(const app_motion_profile_t *p)
{
    if (!p || p->mount >= APP_MOUNT_COUNT || p->follow_camera>2 || p->follow_head>2 ||
        p->neutral_roll_deg< -90 || p->neutral_roll_deg>90 ||
        p->neutral_pitch_deg< -75 || p->neutral_pitch_deg>75) return false;
    for (unsigned i=0; i<3; ++i)
        if (p->yaw_mix[i] < -1000 || p->yaw_mix[i] > 1000 ||
            p->limit[i] > APP_FLIGHT_OUTPUT_MAX || p->minimum[i] > p->limit[i]) return false;
    return true;
}

bool app_motion_profile_ready(const app_motion_profile_t *p)
{
    if (!app_motion_profile_valid(p) || !p->calibrated) return false;
    for (unsigned i=0; i<3; ++i) if (p->yaw_mix[i] && p->limit[i]) return true;
    return false;
}

bool app_motion_profile_adopt_follow(app_motion_profile_t *p,uint8_t camera,uint8_t head)
{
    if(!app_motion_profile_ready(p) || camera<1 || camera>2 || head<1 || head>2)return false;
    bool changed=false;
    if(!p->follow_camera){p->follow_camera=camera;changed=true;}
    if(!p->follow_head){p->follow_head=head;changed=true;}
    return changed;
}

void app_motion_profile_flight(const app_motion_profile_t *p, app_flight_config_t *out)
{
    app_flight_default_config(out);
    if (!out || !app_motion_profile_valid(p)) return;
    /* Compose rotations of the established reference FRD frame. */
    static const float maps[APP_MOUNT_COUNT][3][3]={
        {{0,-1,0},{-1,0,0},{0,0,-1}},
        {{-1,0,0},{0,1,0},{0,0,-1}},
        {{0,0,1},{-1,0,0},{0,-1,0}},
        {{0,0,1},{1,0,0},{0,1,0}},
    };
    memcpy(out->sensor_to_body,maps[p->mount],sizeof(out->sensor_to_body));
    out->neutral_roll_deg=p->neutral_roll_deg;
    out->neutral_pitch_deg=p->neutral_pitch_deg;
    out->max_output_permille=APP_FLIGHT_OUTPUT_MAX;
}

bool app_motion_profile_adopt_airframe(app_motion_profile_t *p)
{
    if(!app_motion_profile_ready(p) || !p->yaw_mix[0] || !p->limit[0])return false;
    bool changed=false;
    for(unsigned i=1;i<3;++i) {
        if(p->yaw_mix[i]) { p->yaw_mix[i]=0;changed=true; }
        if(!p->limit[i]) { p->limit[i]=p->limit[0];changed=true; }
    }
    return changed;
}

static uint32_t crc32(const uint8_t *p, unsigned n)
{
    uint32_t crc=UINT32_MAX;
    while (n--) {
        crc ^= *p++;
        for (unsigned b=0; b<8; ++b) crc=(crc>>1) ^ (0xEDB88320U & (0U-(crc&1U)));
    }
    return ~crc;
}
static void put16(uint8_t *p, uint16_t v) { p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8); }
static uint16_t get16(const uint8_t *p) { return (uint16_t)(p[0] | (uint16_t)p[1]<<8); }

bool app_motion_profile_encode(const app_motion_profile_t *p, uint8_t out[APP_MOTION_PROFILE_BYTES])
{
    if (!out || !app_motion_profile_valid(p)) return false;
    memset(out,0,APP_MOTION_PROFILE_BYTES);
    out[0]='A'; out[1]='B'; out[2]=APP_MOTION_PROFILE_VERSION; out[3]=APP_MOTION_PROFILE_BYTES;
    out[4]=p->mount; out[5]=p->calibrated;
    for (unsigned i=0; i<3; ++i) {
        put16(out+6+i*2,(uint16_t)p->yaw_mix[i]);
        put16(out+12+i*2,p->minimum[i]); put16(out+18+i*2,p->limit[i]);
    }
    out[24]=p->follow_camera;out[25]=p->follow_head;
    out[26]=(uint8_t)p->neutral_roll_deg;out[27]=(uint8_t)p->neutral_pitch_deg;
    const uint32_t crc=crc32(out,28);
    for (unsigned i=0; i<4; ++i) out[28+i]=(uint8_t)(crc>>(i*8));
    return true;
}

bool app_motion_profile_decode(const uint8_t data[APP_MOTION_PROFILE_BYTES], app_motion_profile_t *out)
{
    if (!data || !out || data[0]!='A' || data[1]!='B' || (data[2]<1U || data[2]>APP_MOTION_PROFILE_VERSION) ||
        data[3]!=APP_MOTION_PROFILE_BYTES || data[5]>1) return false;
    uint32_t crc=0;
    for (unsigned i=0; i<4; ++i) crc|=(uint32_t)data[28+i]<<(8*i);
    if (crc!=crc32(data,28) || (data[2]==1U && (data[24] || data[25])) ||
        (data[2]<3U && (data[26] || data[27]))) return false;
    app_motion_profile_t p={.mount=data[4],.calibrated=data[5]!=0,
        .follow_camera=data[24],.follow_head=data[25],
        .neutral_roll_deg=(int8_t)data[26],.neutral_pitch_deg=(int8_t)data[27]};
    for (unsigned i=0; i<3; ++i) {
        p.yaw_mix[i]=(int16_t)get16(data+6+i*2);
        p.minimum[i]=get16(data+12+i*2); p.limit[i]=get16(data+18+i*2);
    }
    if (!app_motion_profile_valid(&p)) return false;
    *out=p;
    return true;
}
