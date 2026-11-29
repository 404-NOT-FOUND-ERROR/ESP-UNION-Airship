// SPDX-License-Identifier: Apache-2.0
#include "afm_renderer.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif

#define SIDE 480U
#define SLOTS 10U
typedef struct { uint32_t offset; uint16_t remaining; uint8_t value, reserved; } checkpoint_t;
typedef struct {
    checkpoint_t rows[SIDE];
    uint8_t pixels[2][SIDE];
    uint16_t cached_row[2], id;
} sprite_rows_t;
typedef struct {
    uint16_t first,end,x0[SIDE];
    uint32_t fx[SIDE];
    float exact_fx[SIDE];
    float y,height;
} bridge_map_t;
struct afm_renderer {
    const app_face_pack_t *pack;
    const app_face_pose_t *a, *b;
    sprite_rows_t cache[SLOTS];
    bridge_map_t bridge_map[2][4];
    uint8_t color[SIDE][3], mask[SIDE], coverage[SIDE], bridge_coverage[SIDE];
    uint8_t background[3];
    uint16_t solid[256], background565;
    uint8_t white_rgb[256][3];
    uint16_t white565[256];
    uint16_t progress;
    bool ready;
};

static uint32_t le32(const uint8_t *p)
{ return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24; }

static bool token(const app_face_sprite_t *s, const uint8_t *p, checkpoint_t *state)
{
    if (state->offset >= s->bytes) return false;
    const uint8_t t=p[state->offset++];
    if (s->palette) {
        if (!t || state->offset>=s->bytes || p[state->offset]>=s->palette_count) return false;
        state->remaining=t; state->value=p[state->offset++];
    } else {
        state->remaining=(t&15U)+1U; state->value=t>>4;
        if (state->remaining==16U) {
            if (state->offset>=s->bytes) return false;
            state->remaining+=p[state->offset++];
        }
    }
    return true;
}

static bool index_sprite(struct afm_renderer *r, sprite_rows_t *slot, uint16_t id)
{
    if (id>=r->pack->sprite_count) return false;
    const app_face_sprite_t *s=&r->pack->sprites[id];
    if (!s->width || !s->height || s->width>SIDE || s->height>SIDE ||
        s->offset>r->pack->bytes-16U || s->bytes>r->pack->bytes-16U-s->offset ||
        (s->palette && (!s->palette_count || s->palette_count>256U))) return false;
    const uint8_t *data=r->pack->data+16U+s->offset;
    checkpoint_t cursor={0};
    for (unsigned y=0;y<s->height;++y) {
        slot->rows[y]=cursor;
        unsigned left=s->width;
        while (left) {
            if (!cursor.remaining && !token(s,data,&cursor)) return false;
            const unsigned n=cursor.remaining<left?cursor.remaining:left;
            cursor.remaining-=n; left-=n;
        }
    }
    if (cursor.offset!=s->bytes || cursor.remaining) return false;
    slot->id=id; slot->cached_row[0]=slot->cached_row[1]=UINT16_MAX;
    return true;
}

static const uint8_t *sprite_row(struct afm_renderer *r, uint16_t id, uint16_t y)
{
    sprite_rows_t *slot=NULL;
    for (unsigned i=0;i<SLOTS;++i) if (r->cache[i].id==id) {slot=&r->cache[i];break;}
    if (!slot) return NULL;
    const app_face_sprite_t *s=&r->pack->sprites[id];
    if (y>=s->height) return NULL;
    const unsigned bank=y&1U;
    if (slot->cached_row[bank]!=y) {
        checkpoint_t cursor=slot->rows[y];
        const uint8_t *data=r->pack->data+16U+s->offset;
        unsigned at=0;
        while (at<s->width) {
            if (!cursor.remaining && !token(s,data,&cursor)) return NULL;
            const unsigned left=s->width-at,n=cursor.remaining<left?cursor.remaining:left;
            memset(slot->pixels[bank]+at,cursor.value,n);
            at+=n;cursor.remaining-=n;
        }
        slot->cached_row[bank]=y;
    }
    return slot->pixels[bank];
}

static const app_face_pose_t *pose(const app_face_clip_t *c,uint16_t frame)
{
    if (!c || !c->transition_frames || !c->body_frames || !c->entry || !c->body || !c->exit) return NULL;
    if (frame<c->transition_frames) return &c->entry[frame];
    frame-=c->transition_frames;
    if (frame<c->body_frames) return &c->body[frame];
    frame-=c->body_frames;
    return frame<c->transition_frames?&c->exit[frame]:NULL;
}

static void rgb(uint32_t c,uint8_t *out)
{ out[0]=(uint8_t)(c>>16);out[1]=(uint8_t)(c>>8);out[2]=(uint8_t)c; }

static void hsv(uint32_t c,float *out)
{
    const float r=(float)((c>>16)&255U)/255.0f,g=(float)((c>>8)&255U)/255.0f,b=(float)(c&255U)/255.0f;
    const float max=fmaxf(r,fmaxf(g,b)),min=fminf(r,fminf(g,b)),d=max-min;
    float h=0;
    if (d>0) h=max==r?fmodf((g-b)/d+6.0f,6.0f):max==g?(b-r)/d+2.0f:(r-g)/d+4.0f;
    out[0]=h/6.0f;out[1]=max>0?d/max:0;out[2]=max;
}

static void hue(uint32_t a,uint32_t b,float u,uint8_t *out)
{
    if (u<=0) {rgb(a,out);return;} if(u>=1) {rgb(b,out);return;}
    float x[3],y[3];hsv(a,x);hsv(b,y);
    const float h=fmodf(x[0]+(fmodf(y[0]-x[0]+1.5f,1.0f)-0.5f)*u+1.0f,1.0f);
    const float s=x[1]+(y[1]-x[1])*u,v=x[2]+(y[2]-x[2])*u;
    for (unsigned i=0;i<3;++i) {
        const float k=fmodf(5.0f-2.0f*i+h*6.0f,6.0f);
        out[i]=(uint8_t)lroundf(255.0f*v*(1.0f-s*fmaxf(0,fminf(fminf(k,4.0f-k),1.0f))));
    }
}

static void background(struct afm_renderer *r,const app_face_clip_t *c,uint16_t frame,uint8_t *out)
{
    const unsigned n=c->transition_frames;
    if (frame>=n && frame<n+c->body_frames) {rgb(c->color,out);return;}
    const bool entry=frame<n;
    float u=(float)(entry?frame:frame-n-c->body_frames)/(float)(n-1U);
    u=fminf(1,fmaxf(0,(u-.08f)/.92f));u=u*u*(3-2*u);
    hue(entry?r->pack->base_color:c->color,entry?c->color:r->pack->base_color,u,out);
}

static void solid_table(struct afm_renderer *r)
{
    for(unsigned w=0;w<16U;++w)for(unsigned p=0;p<16U;++p) {
        const unsigned white=w*17U,pupil=(p*17U*white+127U)/255U;
        unsigned rgb8[3];
        for(unsigned c=0;c<3;++c) {
            const unsigned v=(r->background[c]*(255U-white)+255U*white+127U)/255U;
            rgb8[c]=(v*(255U-pupil)+127U)/255U;
        }
        r->solid[w*16U+p]=(uint16_t)((rgb8[0]>>3)<<11|(rgb8[1]>>2)<<5|(rgb8[2]>>3));
    }
    r->background565=r->solid[0];
    for(unsigned a=0;a<256U;++a) {
        for(unsigned c=0;c<3;++c)
            r->white_rgb[a][c]=(uint8_t)((r->background[c]*(255U-a)+255U*a+127U)/255U);
        r->white565[a]=(uint16_t)((r->white_rgb[a][0]>>3)<<11|
            (r->white_rgb[a][1]>>2)<<5|(r->white_rgb[a][2]>>3));
    }
}

afm_renderer_handle_t afm_renderer_create(const app_face_pack_t *pack)
{
    if (!pack || !pack->data || pack->bytes<16U || memcmp(pack->data,"AFM1",4U) ||
        le32(pack->data+4U)!=1U || le32(pack->data+8U)!=pack->sprite_count ||
        le32(pack->data+12U)!=pack->bytes-16U || !pack->sprites) return NULL;
#ifdef ESP_PLATFORM
    struct afm_renderer *r=heap_caps_calloc(1,sizeof(*r),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
#else
    struct afm_renderer *r=calloc(1,sizeof(*r));
#endif
    if (r) {r->pack=pack;for(unsigned i=0;i<SLOTS;++i)r->cache[i].id=APP_FACE_NO_SPRITE;}
    return r;
}
void afm_renderer_destroy(afm_renderer_handle_t r) {free(r);}
size_t afm_renderer_workspace_bytes(void) {return sizeof(struct afm_renderer);}

static bool prepare(struct afm_renderer *r)
{
    uint16_t ids[SLOTS];unsigned count=0;
    for (unsigned side=0;side<2;++side) {
        const app_face_pose_t *p=side?r->b:r->a;
        if (!p) continue;
        for (unsigned layer=0;layer<5;++layer) {
            const app_face_ref_t *ref=layer==4?&p->accent:&p->layers[layer];
            const uint16_t id=ref->sprite;
            if(id==APP_FACE_NO_SPRITE)continue;
            if(id>=r->pack->sprite_count || ref->x>=ref->right || ref->y>=ref->bottom ||
                ref->right>SIDE || ref->bottom>SIDE || ref->flip>1U) return false;
            const app_face_sprite_t *s=&r->pack->sprites[id];
            if(s->width!=ref->right-ref->x || s->height!=ref->bottom-ref->y ||
                (layer<4U && s->palette))return false;
            bool found=false;
            for(unsigned j=0;j<count;++j) if(ids[j]==id)found=true;
            if(!found)ids[count++]=id;
        }
    }
    for(unsigned i=0;i<count;++i) {
        bool found=false;
        for(unsigned k=0;k<SLOTS;++k)if(r->cache[k].id==ids[i])found=true;
        if(found)continue;
        for(unsigned k=0;k<SLOTS;++k) {
            bool pinned=false;
            for(unsigned j=0;j<count;++j)if(r->cache[k].id==ids[j])pinned=true;
            if(!pinned) {if(!index_sprite(r,&r->cache[k],ids[i]))return false;found=true;break;}
        }
        if(!found)return false;
    }
    return true;
}
bool afm_renderer_set(afm_renderer_handle_t r,const app_face_clip_t *c,uint16_t frame)
{
    if(r)r->ready=false;
    if(!r || !(r->a=pose(c,frame)))return false;
    r->b=NULL;r->progress=0;r->ready=prepare(r);
    if(r->ready) {background(r,c,frame,r->background);solid_table(r);}
    return r->ready;
}
bool afm_renderer_bridge(afm_renderer_handle_t r,const app_face_clip_t *a,uint16_t af,
    const app_face_clip_t *b,uint16_t bf,uint16_t u)
{
    if(r)r->ready=false;
    if(!r || !(r->a=pose(a,af)) || !(r->b=pose(b,bf)) || u>256U)return false;
    r->progress=u;r->ready=prepare(r);
    if(r->ready) {
        uint8_t x[3],y[3];background(r,a,af,x);background(r,b,bf,y);
        for(unsigned i=0;i<3;++i)r->background[i]=(uint8_t)((x[i]*(256U-u)+y[i]*u+128U)/256U);
        solid_table(r);
        const float t=(float)u/256.0f;
        for(unsigned layer=0;layer<4;++layer) {
            const app_face_ref_t *left=&r->a->layers[layer],*right=&r->b->layers[layer];
            const bool both=left->sprite!=APP_FACE_NO_SPRITE && right->sprite!=APP_FACE_NO_SPRITE;
            const app_face_ref_t *ref=left->sprite!=APP_FACE_NO_SPRITE?left:right;
            const float px=both?left->x+(right->x-left->x)*t:ref->x;
            const float py=both?left->y+(right->y-left->y)*t:ref->y;
            const float pr=both?left->right+(right->right-left->right)*t:ref->right;
            const float pb=both?left->bottom+(right->bottom-left->bottom)*t:ref->bottom;
            for(unsigned side=0;side<2;++side) {
                bridge_map_t *m=&r->bridge_map[side][layer];m->first=m->end=0;m->y=py;m->height=pb-py;
                const app_face_ref_t *source=side?right:left;
                if(source->sprite==APP_FACE_NO_SPRITE)continue;
                const app_face_sprite_t *s=&r->pack->sprites[source->sprite];
                m->first=(uint16_t)fmaxf(0,ceilf(px-.5f));
                m->end=(uint16_t)fminf(SIDE,ceilf(pr-.5f));
                for(unsigned at=m->first;at<m->end;++at) {
                    float sx=((at+.5f-px)*s->width/(pr-px))-.5f;
                    if(source->flip)sx=s->width-1.0f-sx;
                    sx=fmaxf(0,fminf(s->width-1.0f,sx));
                    m->x0[at]=(uint16_t)sx;m->exact_fx[at]=sx-m->x0[at];
                    m->fx[at]=(uint32_t)(m->exact_fx[at]*65536.0f+.5f);
                }
            }
        }
    }
    return r->ready;
}

static bool alpha_row(struct afm_renderer *r,const app_face_ref_t *ref,
    const bridge_map_t *m,unsigned py,uint8_t *out)
{
    memset(out,0,SIDE);
    if(ref->sprite==APP_FACE_NO_SPRITE || py+.5f<m->y || py+.5f>=m->y+m->height)return true;
    const app_face_sprite_t *s=&r->pack->sprites[ref->sprite];
    float sy=((py+.5f-m->y)*s->height/m->height)-.5f;
    sy=fmaxf(0,fminf(s->height-1.0f,sy));
    const unsigned y0=(unsigned)sy,y1=y0+1U<s->height?y0+1U:y0;
    const uint8_t *r0=sprite_row(r,ref->sprite,(uint16_t)y0),*r1=sprite_row(r,ref->sprite,(uint16_t)y1);
    if(!r0||!r1)return false;
    const float exact_fy=sy-y0;
    const unsigned fy=(unsigned)(exact_fy*65536.0f+.5f);
    /* Finish one source row before visiting the other pose. Both poses often
     * share a sprite at different Y coordinates; interleaving per pixel made
     * the two-row decoder cache evict and re-decode itself for every pixel. */
    for(unsigned px=m->first;px<m->end;++px) {
        const unsigned x0=m->x0[px],x1=x0+1U<s->width?x0+1U:x0;
        if(r0[x0]==r0[x1] && r0[x0]==r1[x0] && r0[x0]==r1[x1]) {
            out[px]=r0[x0]*17U;continue;
        }
        const unsigned fx=m->fx[px];
        const uint32_t top=r0[x0]*(65536U-fx)+r0[x1]*fx;
        const uint32_t bottom=r1[x0]*(65536U-fx)+r1[x1]*fx;
        const uint64_t alpha=((uint64_t)top*(65536U-fy)+(uint64_t)bottom*fy)*17U;
        const uint32_t fraction=(uint32_t)alpha;
        /* Q16 error is below .004 alpha units. Only near a rounding boundary
         * needs the original float expression; all other pixels stay integer. */
        if(fraction>=2126512128U && fraction<=2168455168U) {
            const float ex=m->exact_fx[px];
            out[px]=(uint8_t)lroundf(((r0[x0]*(1-ex)+r0[x1]*ex)*(1-exact_fy)+
                (r1[x0]*(1-ex)+r1[x1]*ex)*exact_fy)*17.0f);
        } else out[px]=(uint8_t)((alpha+2147483648ULL)>>32);
    }
    return true;
}

static bool coverage(struct afm_renderer *r,const app_face_ref_t *a,const app_face_ref_t *b,unsigned y)
{
    memset(r->coverage,0,SIDE);
    if(!b) {
        if(a->sprite==APP_FACE_NO_SPRITE || y<a->y || y>=a->bottom)return true;
        const app_face_sprite_t *s=&r->pack->sprites[a->sprite];
        const uint8_t *pixels=sprite_row(r,a->sprite,(uint16_t)(y-a->y));
        if(!pixels || s->width!=a->right-a->x || s->height!=a->bottom-a->y)return false;
        for(unsigned x=0;x<s->width;++x)r->coverage[a->x+x]=pixels[a->flip?s->width-1U-x:x]*17U;
        return true;
    }
    if(a->sprite==APP_FACE_NO_SPRITE && b->sprite==APP_FACE_NO_SPRITE)return true;
    const bool both=a->sprite!=APP_FACE_NO_SPRITE && b->sprite!=APP_FACE_NO_SPRITE;
    const app_face_ref_t *ref=a->sprite!=APP_FACE_NO_SPRITE?a:b;
    const float u=(float)r->progress/256.0f;
    const float x=both?a->x+(b->x-a->x)*u:ref->x,y0=both?a->y+(b->y-a->y)*u:ref->y;
    const float right=both?a->right+(b->right-a->right)*u:ref->right,bottom=both?a->bottom+(b->bottom-a->bottom)*u:ref->bottom;
    if(y+.5f<y0 || y+.5f>=bottom)return true;
    const unsigned first=(unsigned)fmaxf(0,floorf(x)),end=(unsigned)fminf(SIDE,ceilf(right));
    const unsigned layer=(unsigned)(a-r->a->layers);
    if(!alpha_row(r,a,&r->bridge_map[0][layer],y,r->coverage) ||
       !alpha_row(r,b,&r->bridge_map[1][layer],y,r->bridge_coverage))return false;
    for(unsigned at=first;at<end;++at) {
        const unsigned av=r->coverage[at],bv=r->bridge_coverage[at];
        r->coverage[at]=(uint8_t)((av*(256U-r->progress)+bv*r->progress+128U)/256U);
    }
    return true;
}
static void accent(struct afm_renderer *r,const app_face_ref_t *ref,unsigned y,unsigned weight)
{
    if(!weight || ref->sprite==APP_FACE_NO_SPRITE || y<ref->y || y>=ref->bottom)return;
    const app_face_sprite_t *s=&r->pack->sprites[ref->sprite];
    const uint8_t *p=sprite_row(r,ref->sprite,(uint16_t)(y-ref->y));
    if(!p || !s->palette)return;
    for(unsigned x=0;x<s->width;++x) {
        const uint32_t color=s->palette[p[ref->flip?s->width-1U-x:x]];
        const unsigned alpha=((color&255U)*weight+128U)/256U;
        for(unsigned c=0;c<3;++c) {
            const unsigned v=(color>>(24U-c*8U))&255U;
            r->color[ref->x+x][c]=(uint8_t)((r->color[ref->x+x][c]*(255U-alpha)+v*alpha+127U)/255U);
        }
    }
}

static bool solid_row(struct afm_renderer *r,unsigned y,uint16_t *out)
{
    if(r->b)return false;
    const app_face_ref_t *accent=&r->a->accent,*left=&r->a->layers[0],*right=&r->a->layers[2];
    if(left->sprite!=APP_FACE_NO_SPRITE && right->sprite!=APP_FACE_NO_SPRITE &&
        left->x<right->right && right->x<left->right &&
        left->y<right->bottom && right->y<left->bottom)return false;
    for(unsigned x=0;x<SIDE;++x)out[x]=r->background565;
    const app_face_sprite_t *as=NULL;
    const uint8_t *ap=NULL;
    if(accent->sprite!=APP_FACE_NO_SPRITE && y>=accent->y && y<accent->bottom) {
        as=&r->pack->sprites[accent->sprite];
        ap=sprite_row(r,accent->sprite,(uint16_t)(y-accent->y));
        if(!as->palette || !ap)return false;
        for(unsigned i=0;i<as->width;++i) {
            const unsigned x=accent->x+i;
            const uint32_t value=as->palette[ap[accent->flip?as->width-1U-i:i]];
            const unsigned alpha=value&255U;
            if(!alpha)continue;
            for(unsigned c=0;c<3;++c)r->color[x][c]=(uint8_t)((r->background[c]*(255U-alpha)+
                ((value>>(24U-c*8U))&255U)*alpha+127U)/255U);
            out[x]=(uint16_t)((r->color[x][0]>>3)<<11|(r->color[x][1]>>2)<<5|(r->color[x][2]>>3));
        }
    }
    for(unsigned eye=0;eye<2;++eye) {
        const app_face_ref_t *white=&r->a->layers[eye*2U],*pupil=&r->a->layers[eye*2U+1U];
        if(white->sprite==APP_FACE_NO_SPRITE || y<white->y || y>=white->bottom)continue;
        const unsigned w=white->right-white->x;
        const uint8_t *wp=sprite_row(r,white->sprite,(uint16_t)(y-white->y));
        const uint8_t *pp=pupil->sprite!=APP_FACE_NO_SPRITE && y>=pupil->y && y<pupil->bottom?
            sprite_row(r,pupil->sprite,(uint16_t)(y-pupil->y)):NULL;
        if(!wp)return false;
        for(unsigned i=0;i<w;++i) {
            const unsigned x=white->x+i,wa=wp[white->flip?w-1U-i:i];
            unsigned pa=0;
            if(pp && x>=pupil->x && x<pupil->right)pa=pp[pupil->flip?pupil->right-1U-x:x-pupil->x];
            const bool decorated=ap && x>=accent->x && x<accent->right &&
                (as->palette[ap[accent->flip?accent->right-1U-x:x-accent->x]]&255U)!=0;
            if(!decorated)out[x]=r->solid[wa*16U+pa];
            else {
                const unsigned white_alpha=wa*17U,pupil_alpha=(pa*17U*white_alpha+127U)/255U;
                for(unsigned c=0;c<3;++c) {
                    const unsigned v=(r->color[x][c]*(255U-white_alpha)+255U*white_alpha+127U)/255U;
                    r->color[x][c]=(uint8_t)((v*(255U-pupil_alpha)+127U)/255U);
                }
                out[x]=(uint16_t)((r->color[x][0]>>3)<<11|(r->color[x][1]>>2)<<5|(r->color[x][2]>>3));
            }
        }
    }
    return true;
}
static bool bridge_solid_row(struct afm_renderer *r,unsigned y,uint16_t *out,bool *used)
{
    *used=false;
    if(!r->b)return true;
    const app_face_ref_t *aa=&r->a->accent,*ba=&r->b->accent;
    if((r->progress<256U && aa->sprite!=APP_FACE_NO_SPRITE && y>=aa->y && y<aa->bottom) ||
       (r->progress && ba->sprite!=APP_FACE_NO_SPRITE && y>=ba->y && y<ba->bottom))return true;
    /* Independent eyes can composite directly into RGB565. Overlap and
     * colored accent rows retain the generic compositor and its layer order. */
    const bridge_map_t *left=&r->bridge_map[r->a->layers[0].sprite==APP_FACE_NO_SPRITE][0];
    const bridge_map_t *right=&r->bridge_map[r->a->layers[2].sprite==APP_FACE_NO_SPRITE][2];
    if(left->end>right->first && right->end>left->first)return true;
    for(unsigned x=0;x<SIDE;++x)out[x]=r->background565;
    for(unsigned eye=0;eye<2;++eye) {
        const unsigned w=eye*2U,p=w+1U;
        if(!coverage(r,&r->a->layers[w],&r->b->layers[w],y))return false;
        memcpy(r->mask,r->coverage,SIDE);
        if(!coverage(r,&r->a->layers[p],&r->b->layers[p],y))return false;
        for(unsigned x=0;x<SIDE;++x) {
            const unsigned white=r->mask[x];
            if(!white)continue;
            const unsigned pupil=(r->coverage[x]*white+127U)/255U;
            if(!pupil) {out[x]=r->white565[white];continue;}
            unsigned color[3];
            for(unsigned c=0;c<3;++c)color[c]=(r->white_rgb[white][c]*(255U-pupil)+127U)/255U;
            out[x]=(uint16_t)((color[0]>>3)<<11|(color[1]>>2)<<5|(color[2]>>3));
        }
    }
    *used=true;return true;
}
bool afm_renderer_row(afm_renderer_handle_t r,uint16_t y,uint16_t *out)
{
    if(!r || !r->ready || !out || y>=SIDE)return false;
    if(solid_row(r,y,out))return true;
    bool bridge_used=false;
    if(!bridge_solid_row(r,y,out,&bridge_used))return false;
    if(bridge_used)return true;
    for(unsigned x=0;x<SIDE;++x)memcpy(r->color[x],r->background,3);
    accent(r,&r->a->accent,y,256U-r->progress);
    if(r->b)accent(r,&r->b->accent,y,r->progress);
    for(unsigned layer=0;layer<4;++layer) {
        if(!coverage(r,&r->a->layers[layer],r->b?&r->b->layers[layer]:NULL,y))return false;
        const bool pupil=(layer&1U)!=0;
        if(!pupil)memcpy(r->mask,r->coverage,SIDE);
        for(unsigned x=0;x<SIDE;++x) {
            const unsigned a=pupil?(r->coverage[x]*r->mask[x]+127U)/255U:r->coverage[x];
            if(!a)continue;
            for(unsigned c=0;c<3;++c)r->color[x][c]=(uint8_t)((r->color[x][c]*(255U-a)+(pupil?0:255U)*a+127U)/255U);
        }
    }
    for(unsigned x=0;x<SIDE;++x)out[x]=(uint16_t)((r->color[x][0]>>3)<<11|(r->color[x][1]>>2)<<5|(r->color[x][2]>>3));
    return true;
}
