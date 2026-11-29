// SPDX-License-Identifier: Apache-2.0
#include "host_runtime.h"
#include "app_xiaozhi.h"
#include "esp_xiaozhi_info.h"
#include "session_policy.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
/* Access the private close flag only to end this synchronous scheduler;
 * all state transitions and timeout decisions use the production worker. */
#include "../app_xiaozhi.c"
#include "fakes/voice_fixture.h"

struct host_queue { unsigned capacity,size,count,head; unsigned char data[]; };
struct host_mcp { int unused; };
static struct {
    void (*entry)(void *);
    void *context;
    app_xiaozhi_handle_t session;
    app_xiaozhi_snapshot_t snapshot;
    esp_xiaozhi_chat_config_t callbacks;
    uint64_t clock_ms,start_ms,first_retry_ms;
    uint32_t register_ms,connect_ms,check_ms;
    unsigned attempts,starts,closes,steps,checks;
    bool answer,connected,check_requested,finished,stop_requested;
    unsigned lifecycle_case,phase,standby_polls,voice_case,ready_case;
    bool network_offline;
    bool prime_case;
    uint64_t phase_ms;
} host;

int64_t esp_timer_get_time(void) { return (int64_t)host.clock_ms*1000; }
SemaphoreHandle_t xSemaphoreCreateMutex(void) { return calloc(1,1); }
SemaphoreHandle_t xSemaphoreCreateBinary(void) { return calloc(1,1); }
int xSemaphoreTake(SemaphoreHandle_t s,TickType_t t) { (void)t; assert(s); return pdTRUE; }
int xSemaphoreGive(SemaphoreHandle_t s) { assert(s); return pdTRUE; }
void vSemaphoreDelete(SemaphoreHandle_t s) { free(s); }
QueueHandle_t xQueueCreate(unsigned capacity,unsigned size)
{
    struct host_queue *q=calloc(1,sizeof(*q)+capacity*size); assert(q);
    q->capacity=capacity; q->size=size; return q;
}
int xQueueSend(QueueHandle_t q,const void *item,TickType_t t)
{
    (void)t; if(q->count==q->capacity)return 0;
    memcpy(q->data+((q->head+q->count)%q->capacity)*q->size,item,q->size);
    ++q->count; return pdTRUE;
}
int xQueueReceive(QueueHandle_t q,void *out,TickType_t t)
{
    (void)t; if(!q->count)return 0;
    memcpy(out,q->data+q->head*q->size,q->size);
    q->head=(q->head+1U)%q->capacity; --q->count; return pdTRUE;
}
void xQueueReset(QueueHandle_t q) { q->count=0; q->head=0; }
void vQueueDelete(QueueHandle_t q) { free(q); }
int xTaskCreate(void (*entry)(void *),const char *name,unsigned stack,
                void *context,unsigned priority,void *task)
{
    (void)name; (void)stack; (void)priority; (void)task;
    host.entry=entry; host.context=context; return pdPASS;
}
void vTaskDelete(void *task) { (void)task; }
void session_nvs_register(void) {}
app_network_result_t app_network_read(app_network_handle_t n,app_network_snapshot_t *out)
{
    assert(n); memset(out,0,sizeof(*out));
    out->online=!host.network_offline; out->clock_ready=true; out->generation=1;
    return APP_NETWORK_OK;
}
esp_err_t esp_xiaozhi_chat_get_info(esp_xiaozhi_chat_info_t *info)
{
    if(host.attempts>0U && !host.lifecycle_case && !host.voice_case && !host.ready_case) assert(host.clock_ms-host.first_retry_ms>=SESSION_REGISTER_INTERVAL_MS);
    ++host.attempts; host.clock_ms+=host.register_ms;
    info->has_websocket_config=true; return ESP_OK;
}
esp_err_t esp_xiaozhi_chat_free_info(esp_xiaozhi_chat_info_t *info) { (void)info; return ESP_OK; }
esp_err_t esp_mcp_create(esp_mcp_t **out) { *out=calloc(1,sizeof(**out)); assert(*out); return ESP_OK; }
esp_err_t esp_mcp_destroy(esp_mcp_t *mcp) { free(mcp); return ESP_OK; }
esp_err_t esp_xiaozhi_chat_init(esp_xiaozhi_chat_config_t *config,esp_xiaozhi_chat_handle_t *out)
{
    host.callbacks=*config; *out=&host; return ESP_OK;
}
esp_err_t esp_xiaozhi_chat_start(esp_xiaozhi_chat_handle_t chat)
{
    assert(chat); ++host.starts; host.start_ms=host.clock_ms;
    host.connected=false; return ESP_OK;
}
esp_err_t esp_xiaozhi_chat_deinit(esp_xiaozhi_chat_handle_t chat)
{
    assert(chat); ++host.closes;
    if(!host.answer && !host.finished) {
        /* A real timeout must give each new transport its full 15 seconds. */
        assert(host.clock_ms-host.start_ms>=SESSION_CONNECT_TIMEOUT_MS);
    }
    return ESP_OK;
}
esp_err_t esp_xiaozhi_chat_open_audio_channel(esp_xiaozhi_chat_handle_t chat,
                                            const esp_xiaozhi_chat_audio_t *audio,const void *data,int size)
{
    (void)data; (void)size; assert(chat && audio);
    ++host.checks;
    if(host.prime_case && host.checks==1U) {
        assert(app_xiaozhi_post(host.session,APP_XIAOZHI_VOICE_START)==APP_XIAOZHI_OK);
        app_xiaozhi_snapshot_t local;
        assert(app_xiaozhi_read(host.session,&local)==APP_XIAOZHI_OK);
        assert(local.voice_state==APP_XIAOZHI_VOICE_LISTENING && host_voice_fixture.begins==1U);
        assert(!host.session->voice.begun); /* Network hello is still blocked here. */
    }
    host.clock_ms+=host.check_ms; return ESP_OK;
}
esp_err_t esp_xiaozhi_chat_get_audio_params(esp_xiaozhi_chat_handle_t chat,esp_xiaozhi_chat_audio_t *out)
{
    assert(chat); *out=(esp_xiaozhi_chat_audio_t){.format="opus",.sample_rate=24000,.channels=1,.frame_duration=60};
    return ESP_OK;
}
esp_err_t esp_xiaozhi_chat_close_audio_channel(esp_xiaozhi_chat_handle_t chat)
{
    assert(chat); assert(0 && "hello must not send goodbye after negotiation"); return ESP_FAIL;
}
static void disconnect_batch(bool error)
{
    host.callbacks.event_callback(ESP_XIAOZHI_CHAT_EVENT_CHAT_DISCONNECTED,NULL,host.callbacks.event_callback_ctx);
    if(error) {
        esp_xiaozhi_chat_error_info_t info={.code=ESP_FAIL};
        host.callbacks.event_callback(ESP_XIAOZHI_CHAT_EVENT_CHAT_ERROR,&info,host.callbacks.event_callback_ctx);
    }
}
static void lifecycle_step(void)
{
    const app_xiaozhi_state_t state=host.snapshot.state;
    if(host.phase==0U && state==APP_XIAOZHI_CHECKED) {
        host.phase_ms=host.clock_ms;
        disconnect_batch(host.lifecycle_case==2U);
        host.phase=1U;
    } else if(host.phase==1U) {
        if(host.lifecycle_case==2U) {
            assert(state==APP_XIAOZHI_RETRY);
            assert(host.snapshot.error==ESP_FAIL && host.closes==1U);
            /* Failed old-turn captions must not survive a healthy reconnect. */
            host.session->snapshot.voice_state=APP_XIAOZHI_VOICE_FAILED;
            host.phase=4U;
        } else {
            assert(state==APP_XIAOZHI_STANDBY);
            assert(host.snapshot.error==ESP_OK && host.attempts==1U && host.closes==1U);
            host.phase=2U;
        }
    } else if(host.phase==2U) {
        assert(state==APP_XIAOZHI_STANDBY && host.attempts==1U && host.closes==1U);
        ++host.standby_polls;
        host.clock_ms+=1000U;
        if(host.clock_ms-host.phase_ms>=(host.lifecycle_case==4U ? 301000U : 120000U)) {
            assert(app_xiaozhi_post(host.session,APP_XIAOZHI_CHECK_LINK)==APP_XIAOZHI_OK);
            if(host.lifecycle_case==3U) {
                assert(app_xiaozhi_post(host.session,APP_XIAOZHI_STOP)==APP_XIAOZHI_OK);
                host.stop_requested=true;
                host.phase=5U;
            } else host.phase=3U;
        }
    } else if(host.phase==3U || host.phase==4U) {
        assert(state!=APP_XIAOZHI_STANDBY);
        if(state==APP_XIAOZHI_CHECKED) {
            assert(host.snapshot.voice_state!=APP_XIAOZHI_VOICE_FAILED && !host.snapshot.error);
            assert(host.attempts==((host.lifecycle_case==2U || host.lifecycle_case==4U) ? 2U : 1U) && host.checks==2U && host.closes==1U);
            if(host.phase==4U) assert(host.start_ms-host.phase_ms>=SESSION_REGISTER_INTERVAL_MS);
            assert(app_xiaozhi_post(host.session,APP_XIAOZHI_STOP)==APP_XIAOZHI_OK);
            host.stop_requested=true; host.phase=5U;
        }
    } else if(host.phase==5U && state==APP_XIAOZHI_STOPPED) {
        assert(host.stop_requested);
        if(host.lifecycle_case==3U) assert(host.attempts==1U && host.closes==1U);
        else assert(host.attempts==((host.lifecycle_case==2U || host.lifecycle_case==4U) ? 2U : 1U) && host.closes==2U);
        host.finished=true;
        atomic_store(&host.session->closing,true);
    }
}
static void voice_step(void)
{
    const app_xiaozhi_snapshot_t *s=&host.snapshot;
    if(host.phase==0U && s->state==APP_XIAOZHI_CHECKED) {
        if(host.voice_case==5U)host.network_offline=true;
        if (host.voice_case>=6U) {
            static const uint8_t frames[]={3U,0U,0xf8,0xff,0xfe};
            static const app_xiaozhi_prompt_t prompt={.data=frames,.size=sizeof(frames)};
            uint32_t generation=0U;
            assert(app_xiaozhi_prompt(host.session,&prompt,&generation)==APP_XIAOZHI_OK && generation);
            assert(app_xiaozhi_prompt(host.session,&prompt,&generation)==APP_XIAOZHI_BUSY);
            assert(app_xiaozhi_post(host.session,APP_XIAOZHI_VOICE_START)==APP_XIAOZHI_BUSY);
            if (host.voice_case==6U) assert(app_xiaozhi_post(host.session,APP_XIAOZHI_VOICE_CANCEL)==APP_XIAOZHI_OK);
        } else assert(app_xiaozhi_post(host.session,APP_XIAOZHI_VOICE_START)==APP_XIAOZHI_OK);
        if(host.voice_case==2U)assert(app_xiaozhi_post(host.session,APP_XIAOZHI_STOP)==APP_XIAOZHI_OK);
        if(host.voice_case==3U)assert(app_xiaozhi_post(host.session,APP_XIAOZHI_VOICE_CANCEL)==APP_XIAOZHI_OK);
        host.phase=1U;
    } else if(host.phase==1U) {
        if(host.voice_case==2U || host.voice_case==3U || host.voice_case==5U || host.voice_case==6U) {
            const app_xiaozhi_state_t expected=host.voice_case==2U ? APP_XIAOZHI_STOPPED :
                (host.voice_case==3U || host.voice_case==6U) ? APP_XIAOZHI_STANDBY : APP_XIAOZHI_OFFLINE;
            assert(s->state==expected && host_voice_fixture.begins==1U && host_voice_fixture.cancels);
            if(host.voice_case==5U)assert(s->voice_state==APP_XIAOZHI_VOICE_FAILED);
            if(host.voice_case==6U)assert(!host.session->voice.begun && !atomic_load(&host.session->voice.prompt_active));
            host.finished=true;
        } else if(s->voice_state==(host.voice_case==7U ? APP_XIAOZHI_VOICE_THINKING : APP_XIAOZHI_VOICE_LISTENING)) {
            assert(host_voice_fixture.begins==1U);
            if(host.voice_case==7U)assert(s->sent_packets==1U && atomic_load(&host.session->voice.prompt_active));
            if(host.voice_case==1U)disconnect_batch(false);
            else assert(app_xiaozhi_post(host.session,APP_XIAOZHI_VOICE_CANCEL)==APP_XIAOZHI_OK);
            host.phase=2U;
        }
    } else if(host.phase==2U) {
        assert(host_voice_fixture.cancels && host.closes==1U);
        if(host.voice_case==1U) {
            assert(s->state==APP_XIAOZHI_RETRY && s->voice_state==APP_XIAOZHI_VOICE_FAILED);
            host.finished=true;
        } else {
            assert(s->state==APP_XIAOZHI_STANDBY && s->voice_state==APP_XIAOZHI_VOICE_CANCELLED);
            assert(host_voice_fixture.aborts==1U);
            const uint8_t late[]={0xf8,0xff,0xfe};
            host.callbacks.audio_callback(late,sizeof(late),host.callbacks.audio_callback_ctx);
            assert(atomic_load(&host.session->packets)==0U);
            assert(app_xiaozhi_post(host.session,APP_XIAOZHI_VOICE_START)==APP_XIAOZHI_OK);
            host.phase=3U;
        }
    } else if(host.phase==3U && s->voice_state==APP_XIAOZHI_VOICE_LISTENING) {
        assert(host_voice_fixture.begins==2U && s->voice_generation>1U && host.attempts==1U);
        assert(app_xiaozhi_post(host.session,APP_XIAOZHI_STOP)==APP_XIAOZHI_OK);host.phase=4U;
    } else if(host.phase==4U && s->state==APP_XIAOZHI_STOPPED) {
        assert(host.closes==2U);host.finished=true;
    }
    if(host.finished)atomic_store(&host.session->closing,true);
}
static void ready_step(void)
{
    const app_xiaozhi_snapshot_t *s=&host.snapshot;
    if(host.phase==0U && s->state==APP_XIAOZHI_CHECKED) {
        assert(!host_voice_fixture.begins);
        if(host.ready_case==2U) {
            assert(app_xiaozhi_post(host.session,APP_XIAOZHI_VOICE_START)==APP_XIAOZHI_OK);
            host.phase=1U;
        } else {
            /* The ordinary server idle close occurs after a minute. */
            if(host.ready_case==1U)host.clock_ms+=61000U;
            host.phase_ms=host.clock_ms;
            disconnect_batch(false); host.phase=2U;
        }
    } else if(host.phase==1U && s->voice_state==APP_XIAOZHI_VOICE_LISTENING) {
        assert(host_voice_fixture.begins==1U);
        assert(app_xiaozhi_post(host.session,APP_XIAOZHI_VOICE_CANCEL)==APP_XIAOZHI_OK);
        host.phase_ms=host.clock_ms; host.phase=2U;
    } else if(host.phase==2U && s->state==APP_XIAOZHI_STANDBY) {
        assert(host.closes==1U && host.starts==1U);
        if(host.ready_case==3U) {
            assert(app_xiaozhi_post(host.session,APP_XIAOZHI_STOP)==APP_XIAOZHI_OK);
            host.phase_ms=host.clock_ms; host.phase=6U;
        } else {
            const uint8_t late[]={0xf8,0xff,0xfe};
            host.callbacks.audio_callback(late,sizeof(late),host.callbacks.audio_callback_ctx);
            assert(atomic_load(&host.session->packets)==0U);
            host.phase=3U;
        }
    } else if(host.phase==3U) {
        const unsigned previous_begins=host.ready_case==2U ? 1U : 0U;
        assert(host_voice_fixture.begins==previous_begins);
        assert(host.starts==1U && host.attempts==1U && host.closes==1U);
        assert(s->state==APP_XIAOZHI_STANDBY);
        ++host.standby_polls;
        host.clock_ms+=1000U;
        if(host.clock_ms-host.phase_ms>=120000U) {
            /* An idle close remains quiet; the next real voice request reconnects. */
            host.phase_ms=host.clock_ms;
            assert(app_xiaozhi_post(host.session,APP_XIAOZHI_VOICE_START)==APP_XIAOZHI_OK);
            host.phase=7U;
        }
    } else if(host.phase==7U && s->state==APP_XIAOZHI_CHECKED &&
        s->voice_state==APP_XIAOZHI_VOICE_LISTENING) {
        assert(host.starts==2U && host.checks==2U && host.attempts==1U);
        assert(host.clock_ms-host.phase_ms<10000U);
        assert(host_voice_fixture.begins==(host.ready_case==2U ? 2U : 1U));
        assert(app_xiaozhi_post(host.session,APP_XIAOZHI_STOP)==APP_XIAOZHI_OK);
        host.phase=5U;
    } else if(host.phase==5U && s->state==APP_XIAOZHI_STOPPED) {
        assert(host.closes==2U); host.finished=true;
    } else if(host.phase==6U) {
        assert(s->state==APP_XIAOZHI_STOPPED && host.starts==1U && host.closes==1U);
        assert(!host_voice_fixture.begins);
        if(host.clock_ms-host.phase_ms>=20000U)host.finished=true;
    }
    if(host.finished)atomic_store(&host.session->closing,true);
}
void vTaskDelay(TickType_t ticks)
{
    assert(++host.steps<5000U); /* 20ms owner cadence still covers two 15s timeouts + retry. */
    assert(app_xiaozhi_read(host.session,&host.snapshot)==APP_XIAOZHI_OK);
    if(host.finished)return;
    if(host.prime_case) {
        if(host.phase==0U && host.snapshot.voice_state==APP_XIAOZHI_VOICE_LISTENING && host.session->voice.begun) {
            assert(host_voice_fixture.begins==1U && host.attempts==1U && host.checks==1U);
            assert(app_xiaozhi_post(host.session,APP_XIAOZHI_STOP)==APP_XIAOZHI_OK);
            host.phase=1U;
        } else if(host.phase==1U && host.snapshot.state==APP_XIAOZHI_STOPPED) {
            host.finished=true;atomic_store(&host.session->closing,true);return;
        }
    } else if(host.ready_case) {
        ready_step();
        if(host.finished)return;
    } else if(host.voice_case) {
        voice_step();
        if(host.finished)return;
    } else if(host.lifecycle_case) {
        lifecycle_step();
        if(host.finished)return;
    } else if(host.answer) {
        /* Inspect the actual worker publication immediately after slow HTTP. */
        if(!host.connected) assert(host.snapshot.state==APP_XIAOZHI_CONNECTING && host.closes==0U);
        if(host.snapshot.state==APP_XIAOZHI_CHECKED) {
            assert(host.snapshot.link_checks==host.checks && host.snapshot.sample_rate==24000U);
            assert(host.attempts==1U && host.closes==0U);
            if(host.checks<4U) {
                assert(app_xiaozhi_post(host.session,APP_XIAOZHI_CHECK_LINK)==APP_XIAOZHI_OK);
            } else {
                host.stop_requested=true;
                assert(app_xiaozhi_post(host.session,APP_XIAOZHI_STOP)==APP_XIAOZHI_OK);
            }
        }
        if(host.snapshot.state==APP_XIAOZHI_STOPPED) {
            assert(host.stop_requested && host.closes==1U);
            host.finished=true;
            atomic_store(&host.session->closing,true);
            return;
        }
    } else if(host.snapshot.state==APP_XIAOZHI_RETRY) {
        assert(host.snapshot.error==ESP_ERR_TIMEOUT);
        if(host.first_retry_ms==0U) host.first_retry_ms=host.clock_ms;
        if(host.attempts==2U) {
            host.finished=true;
            atomic_store(&host.session->closing,true);
            return;
        }
    }
    host.clock_ms+=ticks;
    if(host.answer && !host.connected && host.clock_ms-host.start_ms>=host.connect_ms) {
        host.connected=true;
        host.callbacks.event_callback(ESP_XIAOZHI_CHAT_EVENT_CHAT_CONNECTED,NULL,host.callbacks.event_callback_ctx);
    }
}

static void run_case(uint64_t initial,uint32_t registration,bool answer)
{
    memset(&host,0,sizeof(host)); host.clock_ms=initial;
    host.register_ms=registration; host.connect_ms=1200U; host.check_ms=2700U; host.answer=answer;
    /* Run to owner exit, then destroy through the public API. */
    assert(app_xiaozhi_create((app_network_handle_t)&host,&host.session)==APP_XIAOZHI_OK);
    host.entry(host.context);
    assert(host.finished);
    assert(app_xiaozhi_destroy(&host.session)==APP_XIAOZHI_OK && !host.session);
    if(answer) assert(host.attempts==1U && host.starts==1U && host.checks==4U);
    else assert(host.attempts==2U && host.starts==2U && host.closes==2U);
}
static void run_lifecycle_case(unsigned scenario)
{
    memset(&host,0,sizeof(host));
    host.clock_ms=1000U; host.register_ms=2300U; host.connect_ms=1200U;
    host.check_ms=2700U; host.answer=true; host.lifecycle_case=scenario;
    assert(app_xiaozhi_create((app_network_handle_t)&host,&host.session)==APP_XIAOZHI_OK);
    host.entry(host.context);
    assert(host.finished && host.phase==5U);
    if(scenario!=2U) assert(host.standby_polls>100U);
    assert(app_xiaozhi_destroy(&host.session)==APP_XIAOZHI_OK && !host.session);
}
static void dialogue_callback_case(void)
{
    struct app_xiaozhi *s=calloc(1,sizeof(*s)); assert(s);
    s->lock=xSemaphoreCreateMutex(); session_voice_init(&s->voice,NULL);
    s->callback.owner=s; s->callback.generation=1U;
    atomic_init(&s->callback_active,true); atomic_init(&s->closing,false); atomic_init(&s->stop,false);
    atomic_init(&s->packets,100U); atomic_store(&s->voice.accepting,true); atomic_store(&s->voice.generation,33U);
    assert(tools_turn(s)==0U);
    atomic_store(&s->voice.primed_generation,33U);
    assert(tools_turn(s)==33U);
    atomic_store(&s->voice.accepting,false);
    assert(tools_turn(s)==33U); /* TTS stop preserves the local lease until drain. */
    atomic_store(&s->voice.accepting,true);
    atomic_store(&s->voice.speech_ended,true); /* This fixture isolates callback presentation, not codec I/O. */
    char text[32]="你好，小智。";
    esp_xiaozhi_chat_text_data_t user={.role=ESP_XIAOZHI_CHAT_TEXT_ROLE_USER,.text=text};
    chat_event(ESP_XIAOZHI_CHAT_EVENT_CHAT_TEXT,&user,&s->callback); text[0]='X';
    assert(strcmp(s->dialogue.view.user,"你好，小智。")==0);
    chat_event(ESP_XIAOZHI_CHAT_EVENT_CHAT_EMOJI,"happy",&s->callback);
    esp_xiaozhi_chat_tts_state_t tts={.state=ESP_XIAOZHI_CHAT_TTS_STATE_START};
    dialogue_event(s,ESP_XIAOZHI_CHAT_EVENT_CHAT_TTS_STATE,&tts);
    tts.state=ESP_XIAOZHI_CHAT_TTS_STATE_SENTENCE_START; tts.text="我们去散步吧。";
    chat_event(ESP_XIAOZHI_CHAT_EVENT_CHAT_TTS_STATE,&tts,&s->callback);
    esp_xiaozhi_chat_text_data_t assistant={.role=1,.text=tts.text};
    chat_event(ESP_XIAOZHI_CHAT_EVENT_CHAT_TEXT,&assistant,&s->callback);
    assert(s->dialogue.count==1U); /* Pinned library emits both sentence and assistant text. */
    session_dialogue_present(&s->dialogue,33U,1U,24000U,60U,true);
    assert(strcmp(s->dialogue.view.assistant,"我们去散步吧。")==0);
    assert(app_xiaozhi_post(s,APP_XIAOZHI_VOICE_CANCEL)==APP_XIAOZHI_OK);
    assert(tools_turn(s)==0U);
    chat_event(ESP_XIAOZHI_CHAT_EVENT_CHAT_TEXT,&user,&s->callback);
    chat_event(ESP_XIAOZHI_CHAT_EVENT_CHAT_TTS_STATE,&tts,&s->callback);
    assert(!s->dialogue.view.generation && !s->dialogue.count && !s->dialogue.view.user[0]);
    atomic_store(&s->voice.cancel,false); atomic_store(&s->voice.accepting,true); atomic_store(&s->voice.generation,34U);
    dialogue_event(s,ESP_XIAOZHI_CHAT_EVENT_CHAT_TEXT,&user);
    assert(s->dialogue.view.generation==34U && !s->dialogue.view.assistant[0]);
    atomic_store(&s->callback_active,false);
    dialogue_event(s,ESP_XIAOZHI_CHAT_EVENT_CHAT_EMOJI,"angry");
    assert(strcmp(s->dialogue.pending_emotion,"neutral")==0);
    vSemaphoreDelete(s->lock); free(s);
}

int main(void)
{
    dialogue_callback_case();
    run_case(1000U,1U,true);
    run_case(1000U,2300U,true);
    run_case(1000U,9999U,true);
    run_case(UINT32_MAX-1000ULL,2300U,true);
    run_case(1000U,2300U,false);
    run_case(UINT32_MAX-1000ULL,2300U,false);
    run_lifecycle_case(1U);
    run_lifecycle_case(2U);
    run_lifecycle_case(3U);
    run_lifecycle_case(4U);
    for(unsigned scenario=1U;scenario<=7U;++scenario) {
        memset(&host,0,sizeof(host)); memset(&host_voice_fixture,0,sizeof(host_voice_fixture));
        host.clock_ms=1000U;host.register_ms=2300U;host.connect_ms=1200U;host.check_ms=2700U;
        host.answer=true;host.voice_case=scenario;host_voice_fixture.enabled=true;
        assert(app_xiaozhi_create_with_audio((app_network_handle_t)&host,(app_audio_handle_t)&host,&host.session)==APP_XIAOZHI_OK);
        host.entry(host.context);assert(host.finished);
        assert(app_xiaozhi_destroy(&host.session)==APP_XIAOZHI_OK && !host.session);
    }
    for(unsigned scenario=1U;scenario<=4U;++scenario) {
        memset(&host,0,sizeof(host)); memset(&host_voice_fixture,0,sizeof(host_voice_fixture));
        host.clock_ms=scenario==4U ? UINT32_MAX-1000ULL : 1000U;
        host.register_ms=2300U;host.connect_ms=1200U;host.check_ms=2700U;
        host.answer=true;host.ready_case=scenario;host_voice_fixture.enabled=true;
        assert(app_xiaozhi_create_with_audio((app_network_handle_t)&host,(app_audio_handle_t)&host,&host.session)==APP_XIAOZHI_OK);
        host.entry(host.context);assert(host.finished);
        assert(app_xiaozhi_destroy(&host.session)==APP_XIAOZHI_OK && !host.session);
    }
    memset(&host,0,sizeof(host));memset(&host_voice_fixture,0,sizeof(host_voice_fixture));
    host.clock_ms=1000U;host.register_ms=2300U;host.connect_ms=1200U;host.check_ms=2700U;
    host.answer=true;host.prime_case=true;host_voice_fixture.enabled=true;
    assert(app_xiaozhi_create_with_audio((app_network_handle_t)&host,(app_audio_handle_t)&host,&host.session)==APP_XIAOZHI_OK);
    host.entry(host.context);assert(host.finished);
    assert(app_xiaozhi_destroy(&host.session)==APP_XIAOZHI_OK && !host.session);
    puts("PASS: 22 real-worker cases, including bounded proactive context, duplicate admission and cancellation before/after dispatch");
    return 0;
}
