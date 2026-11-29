// SPDX-License-Identifier: Apache-2.0
#include "ui_face_raster.h"
#include "app_companion_assets.h"
#include <stdlib.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#else
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif
#define FACE_SIDE 480U
#define FACE_BYTES (FACE_SIDE*FACE_SIDE*sizeof(uint16_t))
typedef struct {
    uint32_t version,activation,now_ms,cue_ms,active_ms;
    const char *emote;
    ui_face_command_t command;
    bool active;
} raster_request_t;
struct ui_face_raster {
    app_expression_player_handle_t player; /* Worker-owned after creation. */
    uint16_t *pixels[2];
    unsigned front;
    raster_request_t request;
    app_expression_player_snapshot_t snapshot,ready_snapshot;
    bool ready,stopping,failed;
#ifdef ESP_PLATFORM
    portMUX_TYPE lock;
    TaskHandle_t task;
    SemaphoreHandle_t done;
#else
    SRWLOCK lock;
    HANDLE task,wake;
    unsigned delay_ms; /* Host-only slow-render fixture. */
#endif
};
static void lock(ui_face_raster_t r)
{
#ifdef ESP_PLATFORM
    portENTER_CRITICAL(&r->lock);
#else
    AcquireSRWLockExclusive(&r->lock);
#endif
}
static void unlock(ui_face_raster_t r)
{
#ifdef ESP_PLATFORM
    portEXIT_CRITICAL(&r->lock);
#else
    ReleaseSRWLockExclusive(&r->lock);
#endif
}
static void wake(ui_face_raster_t r)
{
#ifdef ESP_PLATFORM
    xTaskNotifyGive(r->task);
#else
    SetEvent(r->wake);
#endif
}
static void wait_frame(ui_face_raster_t r)
{
#ifdef ESP_PLATFORM
    (void)r;(void)ulTaskNotifyTake(pdTRUE,pdMS_TO_TICKS(20));
#else
    WaitForSingleObject(r->wake,20);
#endif
}
static void render_worker(ui_face_raster_t r)
{
    uint32_t activation=0,version=0;
    bool dirty=true;
    for(;;) {
        lock(r);
        const bool stop=r->stopping,blocked=r->ready;
        const raster_request_t q=r->request;
        const unsigned back=r->front^1U;
        unlock(r);
        if(stop)break;
        if(blocked){wait_frame(r);continue;}
        bool ok=true;
        if(q.activation!=activation) {
            ok=app_expression_player_set_active(r->player,false,q.active_ms) &&
                app_expression_player_set_active(r->player,q.active,q.active_ms);
            activation=q.activation;dirty=true;
        }
        if(q.version!=version) {
            if(q.active)ok=ok && (q.command==UI_FACE_LISTEN ? app_expression_player_listen(r->player,q.cue_ms) :
                q.command==UI_FACE_CANCEL ? app_expression_player_cancel(r->player,q.cue_ms) :
                app_expression_player_play(r->player,q.emote,q.cue_ms));
            version=q.version;dirty=true;
        }
        dirty=app_expression_player_tick(r->player,q.now_ms) || dirty;
        if(dirty && q.active && ok) {
#ifndef ESP_PLATFORM
            if(r->delay_ms)Sleep(r->delay_ms);
#endif
            ok=app_expression_player_draw(r->player,FACE_SIDE,FACE_SIDE,0,0,FACE_SIDE,FACE_SIDE,
                r->pixels[back],FACE_SIDE*sizeof(uint16_t));
        }
        app_expression_player_snapshot_t snapshot;
        ok=app_expression_player_read(r->player,&snapshot) && ok && !snapshot.failed;
        lock(r);
        if(!ok)r->failed=true;
        if(q.version==r->request.version && q.activation==r->request.activation && !r->stopping) {
            if(dirty && q.active && ok){r->ready_snapshot=snapshot;r->ready=true;}
            else if(!q.active)r->snapshot=snapshot;
            dirty=false;
        } else dirty=true;
        unlock(r);
        wait_frame(r);
    }
}
#ifdef ESP_PLATFORM
static void task_entry(void *ctx)
{
    ui_face_raster_t r=ctx;render_worker(r);xSemaphoreGive(r->done);
    /* No context access after completion; the display owner joins this task. */
    vTaskSuspend(NULL);
}
#else
static DWORD WINAPI task_entry(void *ctx){render_worker(ctx);return 0;}
#endif
static void free_storage(ui_face_raster_t r)
{
    app_expression_player_destroy(r->player);free(r->pixels[0]);free(r->pixels[1]);
#ifdef ESP_PLATFORM
    if(r->done)vSemaphoreDelete(r->done);
#else
    if(r->task)CloseHandle(r->task);
    if(r->wake)CloseHandle(r->wake);
#endif
    free(r);
}
ui_face_raster_t ui_face_raster_create(uint32_t now_ms)
{
    ui_face_raster_t r=calloc(1,sizeof(*r));if(!r)return NULL;
#ifdef ESP_PLATFORM
    r->lock=(portMUX_TYPE)portMUX_INITIALIZER_UNLOCKED;r->done=xSemaphoreCreateBinary();
    if(!r->done){free_storage(r);return NULL;}
    for(unsigned i=0;i<2;++i)r->pixels[i]=heap_caps_malloc(FACE_BYTES,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
#else
    InitializeSRWLock(&r->lock);r->wake=CreateEvent(NULL,FALSE,FALSE,NULL);
    if(!r->wake){free_storage(r);return NULL;}
    const char *delay=getenv("AIRBOAT_PC_FACE_DELAY_MS");
    if(delay){unsigned v=(unsigned)strtoul(delay,NULL,10);r->delay_ms=v<=1000?v:0;}
    for(unsigned i=0;i<2;++i)r->pixels[i]=malloc(FACE_BYTES);
#endif
    r->player=app_expression_player_create(now_ms);
    if(!r->player || !r->pixels[0] || !r->pixels[1]){free_storage(r);return NULL;}
    if(!app_expression_player_set_active(r->player,true,now_ms) ||
       !app_expression_player_draw(r->player,FACE_SIDE,FACE_SIDE,0,0,FACE_SIDE,FACE_SIDE,r->pixels[0],960) ||
       !app_expression_player_read(r->player,&r->snapshot)){free_storage(r);return NULL;}
    r->request=(raster_request_t){.now_ms=now_ms,.emote="neutral"};
#ifdef ESP_PLATFORM
    if(xTaskCreateWithCaps(task_entry,"face_raster",6144,r,1,&r->task,
        MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT)!=pdPASS){free_storage(r);return NULL;}
#else
    r->task=CreateThread(NULL,0,task_entry,r,0,NULL);
    if(!r->task){free_storage(r);return NULL;}
#endif
    return r;
}
bool ui_face_raster_active(ui_face_raster_t r,bool active,uint32_t now_ms)
{
    if(!r)return false;
    lock(r);r->request.active=active;r->request.active_ms=r->request.cue_ms=r->request.now_ms=now_ms;
    ++r->request.activation;++r->request.version;r->request.command=UI_FACE_PLAY;r->request.emote="neutral";
    r->ready=false;unlock(r);wake(r);return true;
}
bool ui_face_raster_command(ui_face_raster_t r,ui_face_command_t command,const char *emote,uint32_t now_ms)
{
    if(!r || command>UI_FACE_CANCEL)return false;
    const app_companion_emote_t *entry=command==UI_FACE_PLAY ? app_companion_assets_find(emote) : NULL;
    if(command==UI_FACE_PLAY && !entry)return false;
    lock(r);const bool allowed=r->request.active && !r->stopping;
    if(allowed) {
        ++r->request.version;r->request.command=command;r->request.emote=entry?entry->name:"neutral";
        r->request.cue_ms=r->request.now_ms=now_ms;r->ready=false;
    }
    unlock(r);if(allowed)wake(r);return allowed;
}
bool ui_face_raster_poll(ui_face_raster_t r,uint32_t now_ms)
{
    if(!r)return false;
    lock(r);r->request.now_ms=now_ms;const bool changed=r->ready;
    if(changed){r->front^=1U;r->snapshot=r->ready_snapshot;r->ready=false;}
    unlock(r);wake(r);return changed;
}
bool ui_face_raster_draw(ui_face_raster_t r,unsigned x,unsigned y,unsigned w,unsigned h,void *pixels,size_t stride)
{
    if(!r || !pixels || x>FACE_SIDE || w>FACE_SIDE-x || y>FACE_SIDE || h>FACE_SIDE-y || stride<w*2U)return false;
    /* Only this display owner changes front; the worker writes back. */
    const uint16_t *front=r->pixels[r->front];
    for(unsigned row=0;row<h;++row)memcpy((uint8_t *)pixels+row*stride,front+(y+row)*FACE_SIDE+x,w*2U);
    return true;
}
void ui_face_raster_read(ui_face_raster_t r,app_expression_player_snapshot_t *out)
{
    if(!r || !out)return;
    lock(r);*out=r->snapshot;out->active=r->request.active;out->failed|=r->failed;unlock(r);
}
bool ui_face_raster_destroy(ui_face_raster_t *handle)
{
    if(!handle)return false;
    ui_face_raster_t r=*handle;if(!r)return true;
    lock(r);r->stopping=true;unlock(r);wake(r);
#ifdef ESP_PLATFORM
    if(xSemaphoreTake(r->done,pdMS_TO_TICKS(1000))!=pdTRUE)return false;
    vTaskDeleteWithCaps(r->task);
#else
    if(WaitForSingleObject(r->task,1000)!=WAIT_OBJECT_0)return false;
#endif
    free_storage(r);*handle=NULL;return true;
}
