// SPDX-License-Identifier: Apache-2.0
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "ui_face_raster.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static app_expression_player_snapshot_t snapshot;
static void frame(ui_face_raster_t r,uint32_t now)
{
    const ULONGLONG end=GetTickCount64()+3000;
    while(GetTickCount64()<end) {
        if(ui_face_raster_poll(r,now)){ui_face_raster_read(r,&snapshot);assert(!snapshot.failed);return;}
        Sleep(2);
    }
    assert(!"frame deadline");
}
int main(void)
{
    assert(getenv("AIRBOAT_PC_FACE_DELAY_MS") && atoi(getenv("AIRBOAT_PC_FACE_DELAY_MS"))==180);
    ui_face_raster_t r=ui_face_raster_create(0);assert(r);
    assert(ui_face_raster_active(r,true,0));frame(r,0);
    uint16_t *a=malloc(480U*480U*2),*b=malloc(480U*480U*2);assert(a&&b);
    assert(ui_face_raster_draw(r,0,0,480,480,a,960));
    const ULONGLONG start=GetTickCount64();
    assert(ui_face_raster_command(r,UI_FACE_PLAY,"happy",100));
    assert(ui_face_raster_draw(r,0,0,480,480,b,960));
    assert(GetTickCount64()-start<100);assert(!memcmp(a,b,480U*480U*2));
    Sleep(30);assert(ui_face_raster_command(r,UI_FACE_PLAY,"sad",130));
    Sleep(240);assert(ui_face_raster_draw(r,0,0,480,480,b,960));
    assert(!memcmp(a,b,480U*480U*2)); /* Ready/back never overwrites front. */
    frame(r,400);
    const ULONGLONG settled=GetTickCount64()+3000;
    while(strcmp(snapshot.emote,"sad") && GetTickCount64()<settled)frame(r,400);
    assert(!strcmp(snapshot.emote,"sad"));
    assert(!ui_face_raster_command(r,UI_FACE_PLAY,"missing-expression",200));
    assert(ui_face_raster_active(r,false,200));
    ui_face_raster_read(r,&snapshot);assert(!snapshot.active);
    assert(!ui_face_raster_command(r,UI_FACE_LISTEN,NULL,210));
    assert(ui_face_raster_active(r,true,220));
    assert(ui_face_raster_command(r,UI_FACE_LISTEN,NULL,220));
    frame(r,240);assert(snapshot.active && snapshot.listening);
    assert(ui_face_raster_draw(r,0,0,480,480,a,960));
    for(unsigned y=0;y<480;y+=16)assert(ui_face_raster_draw(r,0,y,480,16,b+y*480,960));
    assert(!memcmp(a,b,480U*480U*2));
    assert(ui_face_raster_command(r,UI_FACE_CANCEL,NULL,250));
    assert(ui_face_raster_destroy(&r));assert(!r);assert(ui_face_raster_destroy(&r));
    free(a);free(b);
    puts("PASS real 180ms render stays off display caller, latest cue wins, front is immutable, home/listen and joined teardown");
    return 0;
}
