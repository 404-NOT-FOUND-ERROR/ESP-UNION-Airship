// SPDX-License-Identifier: Apache-2.0
#include "app_expression_player.h"
#include "app_companion_assets.h"
#include "afm_renderer.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static uint32_t frame_hash(afm_renderer_handle_t r,uint16_t *pixels)
{
    uint32_t hash=2166136261U;
    for(unsigned y=0;y<480;++y){
        assert(afm_renderer_row(r,(uint16_t)y,pixels+y*480U));
        for(unsigned x=0;x<480;++x){uint16_t n=pixels[y*480U+x];hash=(hash^(n&255U))*16777619U;hash=(hash^(n>>8))*16777619U;}
    }
    return hash;
}
static double stamp(void){struct timespec t;timespec_get(&t,TIME_UTC);return t.tv_sec+t.tv_nsec/1e9;}
int main(int argc,char **argv)
{
    assert(argc==2);
    const app_face_pack_t *pack=app_companion_face_pack();
    afm_renderer_handle_t r=afm_renderer_create(pack);assert(r);
    uint16_t *full=malloc(480U*480U*2U),*tiled=malloc(480U*480U*2U);assert(full&&tiled);
    const app_face_clip_t *seen[29]={0};unsigned clips=0,frames=0;
    double worst=0,total=0;
    for(size_t n=0;n<app_companion_assets_count();++n){
        const app_companion_emote_t *e=app_companion_assets_at(n);assert(e&&e->motion&&e->fill_square&&e->period_ms==40);
        bool duplicate=false;for(unsigned i=0;i<clips;++i)if(seen[i]==e->motion)duplicate=true;
        if(duplicate)continue;seen[clips++]=e->motion;
        const unsigned count=2U*e->motion->transition_frames+e->motion->body_frames;
        uint32_t first=0,entry=0,body_end=0;
        for(unsigned f=0;f<count;++f){
            const double start=stamp();assert(afm_renderer_set(r,e->motion,(uint16_t)f));
            const uint32_t hash=frame_hash(r,full);const double elapsed=(stamp()-start)*1000;
            total+=elapsed;if(elapsed>worst)worst=elapsed;++frames;
            if(f==0)first=hash;
            if(f==18)entry=hash;
            if(f==19)assert(hash==entry);
            if(f==18U+e->motion->body_frames)body_end=hash;
            if(f==19U+e->motion->body_frames)assert(hash==body_end);
            if(f==count-1U)assert(hash==first);
            if(f==0||f==18||f==19||f==19U+e->motion->body_frames/2U||f==18U+e->motion->body_frames||f==19U+e->motion->body_frames||f==count-1U)
                printf("sample %s %u %u\n",e->motion==app_companion_assets_find("idle")->motion?"idle":e->name,f,hash);
            if(f==19U+e->motion->body_frames/2U){
                char *filename=malloc(strlen(argv[1])+80U);assert(filename);
                sprintf(filename,"%s/native-%s.rgb565",argv[1],e->name);
                FILE *file=fopen(filename,"wb");assert(file);assert(fwrite(full,2,480U*480U,file)==480U*480U);fclose(file);free(filename);
            }
        }
    }
    assert(clips==21&&frames==1954&&app_companion_assets_count()==29);
    /* Current pose is exactly retained at bridge start; end is exactly the target. */
    const app_face_clip_t *from=app_companion_assets_find("shocked")->motion,*to=app_companion_assets_find("happy")->motion;
    assert(afm_renderer_set(r,from,40));const uint32_t a=frame_hash(r,full);
    assert(afm_renderer_bridge(r,from,40,to,0,0));assert(frame_hash(r,full)==a);
    assert(afm_renderer_bridge(r,from,40,to,0,256));const uint32_t b=frame_hash(r,full);
    assert(afm_renderer_set(r,to,0));assert(frame_hash(r,full)==b);
    for(unsigned u=0;u<=256;u+=16){assert(afm_renderer_bridge(r,from,40,to,0,(uint16_t)u));(void)frame_hash(r,full);}
    assert(!afm_renderer_set(r,to,UINT16_MAX));
    app_face_pack_t bad=*pack;bad.bytes=15;assert(!afm_renderer_create(&bad));
    bad=*pack;bad.sprite_count=0;assert(!afm_renderer_create(&bad));
    app_expression_player_handle_t p=app_expression_player_create(UINT32_MAX-100U);assert(p);
    app_expression_player_snapshot_t s;assert(app_expression_player_tick(p,59));
    assert(app_expression_player_read(p,&s)&&s.frame==4);
    assert(app_expression_player_play(p,"shocked",1000));
    assert(app_expression_player_tick(p,1040));
    assert(app_expression_player_play(p,"tried",1040)); /* latest request during bridge */
    (void)app_expression_player_tick(p,1160);(void)app_expression_player_tick(p,1200);
    assert(app_expression_player_read(p,&s)&&!s.failed&&!strcmp(s.emote,"tried"));
    assert(app_expression_player_set_active(p,false,1200));
    assert(!app_expression_player_tick(p,6000));assert(app_expression_player_set_active(p,true,6000));
    assert(app_expression_player_draw(p,480,480,0,0,480,480,full,960));
    for(unsigned y=0;y<480;y+=13){unsigned h=480-y<13?480-y:13;
        assert(app_expression_player_draw(p,480,480,0,(uint16_t)y,480,(uint16_t)h,tiled+y*480U,960));}
    assert(!memcmp(full,tiled,480U*480U*2U));
    assert(app_expression_player_listen(p,6000));
    assert(app_expression_player_draw(p,480,480,0,0,480,480,tiled,960));
    /* Black mask pixels must preserve the green face beneath the listening strip. */
    assert(tiled[34U*480U+174U]==full[34U*480U+174U]);
    assert(app_expression_player_cancel(p,6100));
    assert(app_expression_player_read(p,&s)&&!s.listening);
    (void)app_expression_player_tick(p,7000);
    assert(app_expression_player_read(p,&s)&&!s.listening&&!s.failed);
    assert(app_expression_player_play(p,"happy",7100));
    (void)app_expression_player_tick(p,7300);
    assert(app_expression_player_listen(p,7340));
    (void)app_expression_player_tick(p,7580);
    assert(app_expression_player_read(p,&s)&&s.listening&&!strcmp(s.emote,"neutral"));
    app_expression_player_destroy(p);afm_renderer_destroy(r);free(full);free(tiled);
    printf("RESULT clips=%u frames=%u workspace=%zu mean_ms=%.4f max_ms=%.4f\n",clips,frames,afm_renderer_workspace_bytes(),total/frames,worst);
    return 0;
}
