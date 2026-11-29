// SPDX-License-Identifier: Apache-2.0
/* Deterministic scheduler with production tools owner/callbacks; hardware and HTTP are fixtures. */
#include <assert.h>
#include <stdio.h>
#include "../session_tools.c"
struct host_queue { unsigned capacity, size, count, head; unsigned char data[]; };
struct esp_xiaozhi_camera_ctx { int unused; };
static struct {
    session_tools_handle_t tools;
    esp_mcp_tool_t *tool, *time_tool, *save_tool, *find_tool, *activity_tool, *device_tool;
    unsigned activity_calls;
    bool detecting, scan_empty;
    unsigned camera_busy_count;
    bool sink_full, sink_reject, cancel_countdown;
    uint8_t *saved;
    unsigned offers;
    app_voice_time_request_t applied;
    bool deliver_time;
    bool deliver_device;
    app_voice_device_request_t device_applied;
    unsigned device_calls;
    unsigned time_calls;
    esp_mcp_tool_result_t result;
    uint32_t turn, clock, reads, captures, uploads, releases, processed, transfers, not_ready_count;
    bool camera_live, cancelled_read, cancelled_http, no_endpoint, camera_busy, capture_timeout;
    bool cleanup_failure, http_failure, http_timeout, photo_not_ready, cancel_on_transfer;
    esp_err_t capture_error;
    const char *question, *endpoint, *expected_endpoint;
} fixture;
int64_t esp_timer_get_time(void) { return (int64_t)fixture.clock * 1000LL; }
SemaphoreHandle_t xSemaphoreCreateMutex(void) { return calloc(1U, 1U); }
SemaphoreHandle_t xSemaphoreCreateBinary(void) { return calloc(1U, 1U); }
int xSemaphoreTake(SemaphoreHandle_t s, TickType_t t) { (void)t; assert(s); return pdTRUE; }
int xSemaphoreGive(SemaphoreHandle_t s) { assert(s); return pdTRUE; }
void vSemaphoreDelete(SemaphoreHandle_t s) { free(s); }
QueueHandle_t xQueueCreate(unsigned capacity, unsigned size)
{
    struct host_queue *q=calloc(1U,sizeof(*q)+capacity*size);
    assert(q); q->capacity=capacity; q->size=size; return q;
}
int xQueueSend(QueueHandle_t q,const void *value,TickType_t timeout)
{
    (void)timeout; if(q->count==q->capacity)return 0;
    memcpy(q->data+((q->head+q->count)%q->capacity)*q->size,value,q->size); ++q->count; return pdTRUE;
}
int xQueueReceive(QueueHandle_t q,void *out,TickType_t timeout)
{
    if(!q->count) { if(timeout && fixture.tools)atomic_store(&fixture.tools->closing,true); return 0; }
    memcpy(out,q->data+q->head*q->size,q->size); q->head=(q->head+1U)%q->capacity; --q->count; return pdTRUE;
}
void vQueueDelete(QueueHandle_t q) { assert(q->count==0U); free(q); }
int xTaskCreate(void (*fn)(void *),const char *name,unsigned stack,void *context,unsigned priority,void *task)
{ (void)fn;(void)name;(void)stack;(void)context;(void)priority;(void)task;return pdPASS; }
void vTaskDelete(void *task) { (void)task; }
static app_voice_time_reply_t apply_voice_time(void *context,const app_voice_time_request_t *request)
{
    assert(context==&fixture);
    ++fixture.time_calls; fixture.applied=*request;
    return (app_voice_time_reply_t){.result=APP_VOICE_TIME_OK,.seconds=request->seconds};
}
static app_voice_device_reply_t apply_voice_device(void *context,const app_voice_device_request_t *request)
{
    assert(context==&fixture); ++fixture.device_calls; fixture.device_applied=*request;
    app_voice_device_reply_t reply={.ok=true}; strcpy(reply.text,"Accepted for local application."); return reply;
}
void vTaskDelay(TickType_t ticks)
{
    fixture.clock+=ticks;
    if (fixture.deliver_time) session_tools_service_time(fixture.tools,apply_voice_time,&fixture);
    if (fixture.deliver_device) session_tools_service_device(fixture.tools,apply_voice_device,&fixture);
    if (fixture.cancel_countdown && fixture.clock > 1500U) fixture.turn=0;
}
static uint32_t turn(void *context) { assert(context==&fixture);return fixture.turn; }
esp_mcp_tool_t *esp_mcp_tool_create_ex(const char *name,const char *title,const char *description,esp_mcp_tool_callback_ex_t cb)
{
    assert((!strcmp(name,"self.camera.take_photo") || !strcmp(name,"self.time.manage") ||
        !strcmp(name,"self.camera.save_to_phone") || !strcmp(name,"self.camera.find_person") ||
        !strcmp(name,"self.activity.journal") || !strcmp(name,"self.device.control")) && title && description && cb);
    esp_mcp_tool_t *tool=calloc(1U,sizeof(*tool));assert(tool);tool->callback=cb;
    tool->time=!strcmp(name,"self.time.manage");tool->save=!strcmp(name,"self.camera.save_to_phone");
    tool->find=!strcmp(name,"self.camera.find_person");tool->activity=!strcmp(name,"self.activity.journal");
    tool->device=!strcmp(name,"self.device.control");return tool;
}
esp_mcp_property_t *esp_mcp_property_create(const char *name,int kind)
{ assert(name && kind==ESP_MCP_PROPERTY_TYPE_STRING);return calloc(1U,sizeof(esp_mcp_property_t)); }
esp_mcp_property_t *esp_mcp_property_create_with_int(const char *name,int value)
{ assert(!strcmp(name,"value") && (value==-1 || value==0));return calloc(1U,sizeof(esp_mcp_property_t)); }
esp_mcp_property_t *esp_mcp_property_create_with_string(const char *name,const char *value)
{ assert(!strcmp(name,"mode") && !strcmp(value,"set"));return calloc(1U,sizeof(esp_mcp_property_t)); }
esp_err_t esp_mcp_property_destroy(esp_mcp_property_t *p) { free(p);return ESP_OK; }
esp_err_t esp_mcp_tool_add_property(esp_mcp_tool_t *t,esp_mcp_property_t *p) { assert(t->count<3);t->properties[t->count++]=p;return ESP_OK; }
esp_err_t esp_mcp_tool_set_task_support(esp_mcp_tool_t *t,const char *mode)
{ assert(t && !strcmp(mode,"forbidden"));return ESP_OK; }
esp_err_t esp_mcp_add_tool(esp_mcp_t *mcp,esp_mcp_tool_t *t)
{ assert(mcp);if(t->device)fixture.device_tool=t;else if(t->time)fixture.time_tool=t;else if(t->save)fixture.save_tool=t;
  else if(t->find)fixture.find_tool=t;else if(t->activity)fixture.activity_tool=t;else fixture.tool=t;return ESP_OK; }
esp_err_t esp_mcp_tool_destroy(esp_mcp_tool_t *t) { for(unsigned i=0;i<t->count;++i)free(t->properties[i]);free(t);return ESP_OK; }
esp_err_t esp_mcp_tool_result_set_is_error(esp_mcp_tool_result_t *r,bool error) { r->error=error;return ESP_OK; }
esp_err_t esp_mcp_tool_result_add_text(esp_mcp_tool_result_t *r,const char *text)
{ assert(strlen(text)<sizeof(r->text));strcpy(r->text,text);return ESP_OK; }
const char *esp_mcp_property_list_get_property_string(const esp_mcp_property_list_t *p,const char *name)
{ return !p?NULL:!strcmp(name,"question")?p->question:!strcmp(name,"kind")?p->kind:
    !strcmp(name,"operation")?p->kind:!strcmp(name,"mode")?p->action:!strcmp(name,"note")?p->note:p->action; }
int esp_mcp_property_list_get_property_int(const esp_mcp_property_list_t *p,const char *name)
{ assert(!strcmp(name,"value"));return p?p->value:-1; }
esp_err_t esp_xiaozhi_chat_get_vision_explain(esp_xiaozhi_chat_handle_t chat,char *url,size_t url_size,char *token,size_t token_size)
{
    assert(chat && url_size>=512U && token_size>=512U);
    if(fixture.no_endpoint)return ESP_ERR_INVALID_STATE;
    strcpy(url,fixture.endpoint);strcpy(token,"fixture");return ESP_OK;
}
esp_err_t esp_xiaozhi_chat_process_mcp(esp_xiaozhi_chat_handle_t chat,const char *payload,const char *session)
{
    assert(chat && payload && session && !strcmp(session,"wire-session"));++fixture.processed;
    if(!strcmp(payload,"photo")) {
        esp_mcp_property_list_t p={.question=fixture.question};
        return fixture.tool->callback(&p,&fixture.result);
    }
    if(!strcmp(payload,"book")) {
        const esp_mcp_property_list_t p={.kind="walk",.action="set",.value=900};
        return fixture.time_tool->callback(&p,&fixture.result);
    }
    if(!strncmp(payload,"device:",7)) {
        const esp_mcp_property_list_t p={.kind=fixture.question,.action="set",
            .value=!strcmp(fixture.question,"camera")?0:!strcmp(fixture.question,"follow")?1:
                !strcmp(fixture.question,"music")?3:20};
        return fixture.device_tool->callback(&p,&fixture.result);
    }
    if(!strcmp(payload,"save")) return fixture.save_tool->callback(NULL,&fixture.result);
    if(!strcmp(payload,"find")) return fixture.find_tool->callback(NULL,&fixture.result);
    if(!strcmp(payload,"journal-note:17")) {
        const esp_mcp_property_list_t p={.action="note",.note="风很舒服"};
        return fixture.activity_tool->callback(&p,&fixture.result);
    }
    return ESP_OK;
}
esp_err_t app_vision_start(const app_vision_config_t *c,app_vision_handle_t *out)
{
    assert((c->capture_photo || c->background) && !c->enable_preview && c->camera_epoch);
    if(fixture.camera_busy_count) { --fixture.camera_busy_count;return ESP_ERR_NOT_FINISHED; }
    if(fixture.camera_busy)return ESP_ERR_INVALID_STATE;
    fixture.detecting = c->background;
    assert(!fixture.camera_live);fixture.camera_live=true;++fixture.captures;*out=(app_vision_handle_t)&fixture;return ESP_OK;
}
esp_err_t app_vision_read(app_vision_handle_t h,uint32_t age,app_vision_snapshot_t *out,bool *fresh)
{
    assert(h && age);++fixture.reads;*fresh=false;fixture.clock+=20U;
    if(fixture.cancelled_read)fixture.turn=0U;
    if(fixture.capture_error) {
        *out=(app_vision_snapshot_t){.state=APP_VISION_FAILED,.last_error=fixture.capture_error};
        return ESP_OK;
    }
    *out=(app_vision_snapshot_t){.state=fixture.capture_timeout?APP_VISION_STARTING:
        fixture.detecting ? APP_VISION_RUNNING : APP_VISION_COMPLETED};
    if(fixture.detecting && !fixture.capture_timeout) {
        *fresh = true;
        out->latest.sequence=fixture.reads;
        out->latest.box_count=fixture.scan_empty?0U:1U;
    }
    return ESP_OK;
}
esp_err_t app_vision_stop(app_vision_handle_t h,uint32_t timeout)
{ assert(h && timeout);return fixture.cleanup_failure?ESP_ERR_TIMEOUT:ESP_OK; }
esp_err_t app_vision_destroy(app_vision_handle_t *h)
{ assert(h && *h);fixture.camera_live=false;*h=NULL;return ESP_OK; }
esp_err_t app_vision_take_photo(app_vision_handle_t h,app_vision_photo_t *out)
{
    assert(h && !out->data);++fixture.transfers;
    if(fixture.cancel_on_transfer)fixture.turn=0U;
    if(fixture.photo_not_ready || fixture.transfers<=fixture.not_ready_count)return ESP_ERR_NOT_FOUND;
    out->data=calloc(1U,16U);out->size=16U;return ESP_OK;
}
void app_vision_photo_release(app_vision_photo_t *photo)
{ if(photo->data)++fixture.releases;free(photo->data);memset(photo,0,sizeof(*photo)); }
esp_err_t esp_xiaozhi_camera_create(const esp_xiaozhi_camera_config_t *config,esp_xiaozhi_camera_handle_t **out)
{
    assert(!strcmp(config->explain_url,fixture.expected_endpoint) && !strcmp(config->explain_token,"fixture"));
    *out=calloc(1U,sizeof(**out));return ESP_OK;
}
esp_err_t esp_xiaozhi_camera_destroy(esp_xiaozhi_camera_handle_t *h) { free(h);return ESP_OK; }
esp_err_t esp_xiaozhi_camera_explain_with_options(esp_xiaozhi_camera_handle_t *h,
    const esp_xiaozhi_camera_frame_t *frame,const char *question,char *out,size_t cap,size_t *length,
    const esp_xiaozhi_camera_options_t *options)
{
    assert(h && frame->data && frame->len && question && cap==8192U);
    assert(!fixture.camera_live && !fixture.tools->camera && options->timeout_ms<=30000U);
    ++fixture.uploads;if(fixture.cancelled_http)fixture.turn=0U;
    if(options->cancelled(options->context))return ESP_ERR_INVALID_STATE;
    if(fixture.http_timeout) { fixture.clock+=30001U; return ESP_ERR_TIMEOUT; }
    if(fixture.http_failure)return ESP_ERR_INVALID_RESPONSE;
    strcpy(out,"A red cup");*length=strlen(out);return ESP_OK;
}
static bool photo_sink(void *context, uint8_t *data, size_t size)
{
    assert(context==&fixture);
    if(fixture.sink_full)return false;
    if(data) {
        assert(size==16U);++fixture.offers;
        if(fixture.sink_reject)return false;
        assert(!fixture.saved);fixture.saved=data;fixture.sink_full=true;
    }
    return true;
}
static bool apply_activity(void *context, app_activity_action_t action, uint32_t generation,
    const char *note, char *reply, size_t capacity)
{
    assert(context == &fixture && action == APP_ACTIVITY_NOTE && generation == fixture.turn);
    assert(strcmp(note, "风很舒服") == 0);
    ++fixture.activity_calls;
    snprintf(reply, capacity, "已经记下。");
    return true;
}
static void setup(void)
{
    memset(&fixture,0,sizeof(fixture));fixture.turn=17U;fixture.clock=1000U;fixture.question="What is this?";
    fixture.endpoint=fixture.expected_endpoint="https://example.invalid/vision";
    const app_xiaozhi_tools_t callbacks={.photo=photo_sink,.activity=apply_activity,.context=&fixture};
    assert(session_tools_create(turn,&fixture,&callbacks,&fixture.tools)==ESP_OK);
    assert(session_tools_open(fixture.tools,(void *)&fixture,(void *)&fixture,3U)==ESP_OK);
}
static void run(void)
{
    worker(fixture.tools);
    atomic_store(&fixture.tools->closing,false);
}
static void finish(void)
{
    fixture.cleanup_failure=false;
    assert(session_tools_destroy(&fixture.tools)==ESP_OK);
    (void)esp_mcp_tool_destroy(fixture.tool);assert(!tool_owner && !fixture.camera_live);
    (void)esp_mcp_tool_destroy(fixture.time_tool);
    (void)esp_mcp_tool_destroy(fixture.device_tool);
    (void)esp_mcp_tool_destroy(fixture.find_tool);
    (void)esp_mcp_tool_destroy(fixture.activity_tool);
    (void)esp_mcp_tool_destroy(fixture.save_tool);free(fixture.saved);
}
int main(void)
{
    setup();fixture.deliver_device=true;fixture.question="follow";
    assert(session_tools_dispatch("device:follow","wire-session",fixture.tools)==ESP_OK);
    run();assert(!fixture.result.error && fixture.device_calls==1U &&
        fixture.device_applied.operation==APP_VOICE_DEVICE_FOLLOW && fixture.device_applied.value==1);
    assert(!session_tools_handoff(fixture.tools));
    assert(session_tools_dispatch("device:follow","wire-session",fixture.tools)==ESP_OK);
    run();assert(fixture.device_calls==1U);finish();
    puts("PASS follow mode reaches UI owner once without stealing dialogue handoff");
    setup();fixture.deliver_device=true;fixture.question="volume";
    assert(session_tools_dispatch("device:1","wire-session",fixture.tools)==ESP_OK);
    run();assert(!fixture.result.error && fixture.device_calls==1U && fixture.device_applied.value==20);
    assert(session_tools_dispatch("device:1","wire-session",fixture.tools)==ESP_OK);
    run();assert(!fixture.result.error && fixture.device_calls==1U);
    finish();puts("PASS device operation delivered once and duplicate receipt reused");
    setup();fixture.deliver_device=true;fixture.question="volume";
    assert(session_tools_dispatch_prompt("device:1","wire-session",fixture.tools)==ESP_OK);
    run();assert(fixture.result.error && !fixture.device_calls);finish();
    setup();fixture.question="brightness";
    assert(session_tools_dispatch("device:1","wire-session",fixture.tools)==ESP_OK);
    run();assert(fixture.result.error && !fixture.device_calls);
    session_tools_service_device(fixture.tools,apply_voice_device,&fixture);
    assert(!fixture.device_calls);finish();
    puts("PASS internal prompt and expired device mailbox cannot apply settings");
    setup();fixture.deliver_device=true;fixture.question="camera";
    assert(session_tools_dispatch("device:2","wire-session",fixture.tools)==ESP_OK);
    run();assert(!fixture.result.error && fixture.device_calls==1U && session_tools_handoff(fixture.tools)==17U);
    finish();puts("PASS accepted camera request hands current reply to the preview owner");
    setup();fixture.deliver_device=true;fixture.question="music";
    session_tools_note_user_text(fixture.tools,fixture.turn,"播放将军的小曲");
    assert(session_tools_dispatch("device:music","wire-session",fixture.tools)==ESP_OK);
    run();assert(!fixture.result.error && fixture.device_calls==1U &&
        fixture.device_applied.operation==APP_VOICE_DEVICE_MUSIC &&
        fixture.device_applied.value==APP_AUDIO_TRACK_GENERAL);finish();
    setup();fixture.deliver_device=true;fixture.question="music";
    session_tools_note_user_text(fixture.tools,fixture.turn,"播放帝国进行曲");
    assert(session_tools_dispatch("device:music","wire-session",fixture.tools)==ESP_OK);
    run();assert(!fixture.result.error && fixture.device_calls==1U &&
        fixture.device_applied.value==APP_AUDIO_TRACK_IMPERIAL);finish();
    setup();fixture.deliver_device=true;fixture.question="music";
    session_tools_note_user_text(fixture.tools,fixture.turn,"将军的小曲和帝国进行曲都放一下");
    assert(session_tools_dispatch("device:music","wire-session",fixture.tools)==ESP_OK);
    run();assert(fixture.result.error && !fixture.device_calls &&
        strstr(fixture.result.text,"more than one song"));finish();
    puts("PASS exact spoken song title overrides a wrong model track ID; mixed titles ask first");
    setup();
    assert(session_tools_dispatch_prompt("journal-note:17","wire-session",fixture.tools)==ESP_OK);
    run();assert(fixture.result.error && fixture.activity_calls==0U);
    assert(session_tools_dispatch("journal-note:17","wire-session",fixture.tools)==ESP_OK);
    run();assert(!fixture.result.error && fixture.activity_calls==1U);
    assert(session_tools_dispatch("journal-note:17","wire-session",fixture.tools)==ESP_OK);
    run();assert(!fixture.result.error && fixture.activity_calls==1U);
    assert(session_tools_dispatch("journal-note:17","wire-session",fixture.tools)==ESP_OK);
    ++fixture.turn;
    run();assert(fixture.result.error && fixture.activity_calls==1U);
    assert(session_tools_dispatch("journal-note:17","wire-session",fixture.tools)==ESP_OK);
    run();assert(!fixture.result.error && fixture.activity_calls==2U);
    finish();puts("PASS journal tool ignores internal prompts and expired turns, returns duplicate receipt");
    setup();fixture.camera_busy_count=10U;
    assert(session_tools_dispatch("find","wire-session",fixture.tools)==ESP_OK);
    run();assert(!fixture.result.error && !fixture.camera_live && !fixture.uploads &&
        strstr(fixture.result.text,"person is visible"));finish();
    setup();fixture.scan_empty=true;
    assert(session_tools_dispatch("find","wire-session",fixture.tools)==ESP_OK);
    run();assert(!fixture.result.error && strstr(fixture.result.text,"No person"));finish();
    setup();fixture.cancelled_read=true;
    assert(session_tools_dispatch("find","wire-session",fixture.tools)==ESP_OK);
    run();assert(fixture.result.error && !fixture.camera_live && !fixture.uploads);finish();
    setup();fixture.capture_timeout=true;
    assert(session_tools_dispatch("find","wire-session",fixture.tools)==ESP_OK);
    run();assert(fixture.result.error && !fixture.camera_live && !fixture.uploads);finish();
    setup();assert(session_tools_dispatch_prompt("find","wire-session",fixture.tools)==ESP_OK);
    run();assert(fixture.result.error && !fixture.captures);finish();
    puts("PASS local person scan, busy owner handoff, absence, cancellation and deadline");
    setup();fixture.camera_busy_count=8U;
    assert(session_tools_dispatch("photo","wire-session",fixture.tools)==ESP_OK);
    run();assert(!fixture.result.error && fixture.uploads==1U);finish();
    puts("PASS JPEG waits for the previous detector to release its camera");
    setup();
    assert(session_tools_dispatch("save","wire-session",fixture.tools)==ESP_OK);
    run();assert(!fixture.result.error && fixture.saved && fixture.offers==1U &&
        fixture.uploads==0U && fixture.releases==0U && fixture.clock>=4000U && !fixture.camera_live);
    fixture.sink_full=false;
    assert(session_tools_dispatch("save","wire-session",fixture.tools)==ESP_OK);
    run();assert(fixture.result.error && fixture.captures==1U);
    finish();puts("PASS save tool countdown, ownership transfer, no cloud image upload, same-turn deduplication");
    setup();fixture.cancel_countdown=true;
    assert(session_tools_dispatch("save","wire-session",fixture.tools)==ESP_OK);
    run();assert(fixture.result.error && !fixture.captures && !fixture.saved);finish();
    puts("PASS cancel during countdown allocates no camera");
    setup();assert(session_tools_dispatch_prompt("save","wire-session",fixture.tools)==ESP_OK);
    run();assert(fixture.result.error && !fixture.captures && !fixture.saved);finish();
    puts("PASS proactive prompt cannot invoke the keepsake camera");
    setup();fixture.sink_full=true;
    assert(session_tools_dispatch("save","wire-session",fixture.tools)==ESP_OK);
    run();assert(fixture.result.error && !fixture.captures);finish();
    setup();fixture.sink_reject=true;
    assert(session_tools_dispatch("save","wire-session",fixture.tools)==ESP_OK);
    run();assert(fixture.result.error && fixture.releases==1U && !fixture.saved);finish();
    setup();fixture.cancel_on_transfer=true;
    assert(session_tools_dispatch("save","wire-session",fixture.tools)==ESP_OK);
    run();assert(fixture.result.error && fixture.releases==1U && !fixture.offers);finish();
    puts("PASS pending photo, sink rejection and post-capture cancellation retain/release correct owner");
    setup();fixture.deliver_time=true;
    assert(session_tools_dispatch_prompt("book","wire-session",fixture.tools)==ESP_OK);
    run();assert(fixture.result.error && fixture.time_calls==0U);
    fixture.turn++;
    assert(session_tools_dispatch("book","wire-session",fixture.tools)==ESP_OK);
    run();assert(!fixture.result.error && fixture.time_calls==1U && fixture.applied.seconds==900);
    finish();
    setup();assert(session_tools_dispatch("book","wire-session",fixture.tools)==ESP_OK);
    run();session_tools_service_time(fixture.tools,apply_voice_time,&fixture);
    assert(fixture.result.error && fixture.time_calls==0U);finish();
    setup();fixture.deliver_time=true;
    assert(session_tools_dispatch("book","wire-session",fixture.tools)==ESP_OK);
    fixture.turn=18U;run();assert(fixture.result.error && fixture.time_calls==0U);finish();
    setup();char payload[]="photo",session[]="wire-session";
    assert(session_tools_dispatch(payload,session,fixture.tools)==ESP_OK);
    strcpy(payload,"other");session[0]='x';assert(fixture.captures==0U && fixture.processed==0U);
    run();assert(!fixture.result.error && fixture.uploads==1U && fixture.releases==1U && fixture.tools->photos==1U);
    assert(!strcmp(fixture.result.text,"A red cup"));finish();puts("PASS callback copies and returns before capture; camera releases before HTTPS; success cleanup");
    setup();for(unsigned i=0U;i<4U;++i)assert(session_tools_dispatch("initialize","wire-session",fixture.tools)==ESP_OK);
    assert(session_tools_dispatch("extra","wire-session",fixture.tools)==ESP_ERR_NO_MEM);
    assert(session_tools_quiesce(fixture.tools,100U)==ESP_OK && fixture.tools->queue->count==0U);
    assert(session_tools_dispatch("photo","wire-session",fixture.tools)==ESP_ERR_INVALID_STATE);finish();
    puts("PASS bounded queue; quiesce drains messages and closes admission");
    setup();assert(session_tools_dispatch("photo","wire-session",fixture.tools)==ESP_OK);fixture.turn=18U;
    run();assert(fixture.captures==0U && fixture.result.error);finish();puts("PASS old turn cannot take a photo");
    setup();assert(session_tools_dispatch("photo","wire-session",fixture.tools)==ESP_OK);fixture.tools->connection=4U;
    run();assert(fixture.processed==0U && fixture.captures==0U);finish();puts("PASS old connection is dropped before protocol dispatch");
    setup();fixture.cancelled_read=true;assert(session_tools_dispatch("photo","wire-session",fixture.tools)==ESP_OK);
    run();assert(fixture.result.error && !fixture.camera_live && fixture.uploads==0U && fixture.releases==1U);finish();
    puts("PASS capture cancellation releases JPEG and camera without upload");
    setup();fixture.cancelled_http=true;assert(session_tools_dispatch("photo","wire-session",fixture.tools)==ESP_OK);
    run();assert(fixture.result.error && fixture.tools->state==APP_XIAOZHI_PHOTO_CANCELLED && fixture.releases==1U);finish();
    puts("PASS HTTP cancellation cannot publish image success");
    setup();fixture.capture_timeout=true;assert(session_tools_dispatch("photo","wire-session",fixture.tools)==ESP_OK);
    run();assert(fixture.result.error && fixture.tools->error==ESP_ERR_TIMEOUT && fixture.uploads==0U);finish();
    puts("PASS bounded capture timeout cleans resources");
    setup();fixture.no_endpoint=true;assert(session_tools_dispatch("photo","wire-session",fixture.tools)==ESP_OK);
    run();assert(fixture.captures==0U && fixture.result.error);finish();puts("PASS missing session endpoint performs no capture");
    setup();fixture.camera_busy=true;assert(session_tools_dispatch("photo","wire-session",fixture.tools)==ESP_OK);
    run();assert(fixture.result.error && fixture.uploads==0U);finish();puts("PASS existing preview owner is respected");
    setup();fixture.cleanup_failure=true;assert(session_tools_dispatch("photo","wire-session",fixture.tools)==ESP_OK);
    run();assert(fixture.tools->camera && fixture.uploads==0U && fixture.result.error);
    assert(session_tools_quiesce(fixture.tools,100U)==ESP_ERR_TIMEOUT);finish();puts("PASS cleanup failure retains owner until retry succeeds");
    setup();fixture.http_failure=true;assert(session_tools_dispatch("photo","wire-session",fixture.tools)==ESP_OK);
    run();assert(fixture.result.error && fixture.releases==1U && fixture.tools->photos==0U);finish();
    puts("PASS HTTP failure releases JPEG and leaves success count unchanged");
    setup();fixture.clock=UINT32_MAX-50U;assert(session_tools_dispatch("photo","wire-session",fixture.tools)==ESP_OK);
    run();assert(!fixture.result.error);finish();puts("PASS monotonic millisecond wrap preserves deadline");
    setup();fixture.question="";assert(session_tools_dispatch("photo","wire-session",fixture.tools)==ESP_OK);
    run();assert(fixture.result.error && fixture.captures==0U);finish();puts("PASS empty question fails before camera allocation");
    setup();fixture.http_timeout=true;assert(session_tools_dispatch("photo","wire-session",fixture.tools)==ESP_OK);
    run();assert(fixture.tools->state==APP_XIAOZHI_PHOTO_FAILED && fixture.tools->error==ESP_ERR_TIMEOUT);
    assert(fixture.result.error && fixture.releases==1U && !fixture.tools->photos);finish();
    puts("PASS whole photo deadline is a failure, distinct from user cancellation");
    setup();fixture.capture_error=ESP_ERR_NO_MEM;assert(session_tools_dispatch("photo","wire-session",fixture.tools)==ESP_OK);
    run();assert(fixture.result.error && fixture.tools->error==ESP_ERR_NO_MEM && fixture.uploads==0U);
    assert(strstr(fixture.result.text,"memory") && !strstr(fixture.result.text,"connect the camera"));
    assert(!fixture.camera_live && !fixture.tools->photos);finish();
    puts("PASS real capture failure code survives cleanup and reports memory, not a disconnected camera");
    setup();fixture.not_ready_count=3U;assert(session_tools_dispatch("photo","wire-session",fixture.tools)==ESP_OK);
    run();assert(!fixture.result.error && fixture.transfers==4U && fixture.captures==1U);
    assert(fixture.uploads==1U && fixture.releases==1U && fixture.tools->photos==1U);finish();
    puts("PASS COMPLETED snapshot before worker fence retries JPEG transfer and uploads once");
    setup();fixture.photo_not_ready=true;assert(session_tools_dispatch("photo","wire-session",fixture.tools)==ESP_OK);
    run();assert(fixture.result.error && fixture.tools->error==ESP_ERR_TIMEOUT && fixture.transfers>1U);
    assert(fixture.clock>=9000U && fixture.clock<=9040U && fixture.uploads==0U && fixture.releases==0U);
    assert(!fixture.camera_live);finish();puts("PASS pending JPEG handoff uses original capture deadline and releases camera");
    setup();fixture.not_ready_count=3U;fixture.cancel_on_transfer=true;
    assert(session_tools_dispatch("photo","wire-session",fixture.tools)==ESP_OK);
    run();assert(fixture.result.error && fixture.tools->state==APP_XIAOZHI_PHOTO_CANCELLED);
    assert(fixture.transfers==1U && fixture.uploads==0U && fixture.releases==0U && !fixture.camera_live);
    finish();puts("PASS cancellation during JPEG handoff stops retry without upload");
    setup();fixture.endpoint="http://api.xiaozhi.me/vision/explain";
    fixture.expected_endpoint="https://api.xiaozhi.me/vision/explain";
    assert(session_tools_dispatch("photo","wire-session",fixture.tools)==ESP_OK);
    run();assert(!fixture.result.error && fixture.uploads==1U && fixture.releases==1U);
    finish();puts("PASS official legacy endpoint upgrades to same host and path over verified HTTPS");
    setup();fixture.endpoint=fixture.expected_endpoint="https://api.xiaozhi.me/vision/explain?version=1";
    assert(session_tools_dispatch("photo","wire-session",fixture.tools)==ESP_OK);
    run();assert(!fixture.result.error && fixture.uploads==1U);finish();
    puts("PASS already HTTPS endpoint including query is preserved");
    const char *unsupported[]={"http://other.invalid/vision","http://api.xiaozhi.me/vision/explain?version=1",
        "http://api.xiaozhi.me.evil.invalid/vision/explain","http://api.xiaozhi.me:80/vision/explain"};
    for(unsigned i=0U;i<sizeof(unsupported)/sizeof(unsupported[0]);++i) {
        setup();fixture.endpoint=unsupported[i];
        assert(session_tools_dispatch("photo","wire-session",fixture.tools)==ESP_OK);
        run();assert(fixture.result.error && fixture.tools->error==ESP_ERR_NOT_SUPPORTED);
        assert(fixture.captures==0U && fixture.uploads==0U);finish();
    }
    puts("PASS other HTTP hosts, paths, queries and ports are not silently rewritten");
    puts("photo tools: 21 scenario groups passed");return 0;
}
