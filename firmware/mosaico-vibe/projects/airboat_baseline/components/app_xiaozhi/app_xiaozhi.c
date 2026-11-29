// SPDX-License-Identifier: Apache-2.0
#include "app_xiaozhi.h"
#include "session_policy.h"
#include "session_voice.h"
#include "session_dialogue.h"
#include "session_tools.h"
#include "esp_xiaozhi_chat.h"
#include "esp_xiaozhi_info.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#define REGISTRATION_CACHE_MS 300000U

void session_nvs_register(void);
typedef struct { uint32_t generation; int32_t kind; int32_t error; } session_fact_t;
typedef struct {
    app_xiaozhi_action_t action;
    const app_xiaozhi_prompt_t *prompt;
    uint32_t generation;
} session_command_t;
typedef struct { struct app_xiaozhi *owner; uint32_t generation; } session_callback_t;
struct app_xiaozhi {
    app_network_handle_t network;
    app_network_snapshot_t network_snapshot;
    app_xiaozhi_snapshot_t snapshot;
    app_xiaozhi_snapshot_t published;
    esp_xiaozhi_chat_info_t info;
    esp_xiaozhi_chat_config_t config;
    esp_xiaozhi_chat_audio_t audio;
    esp_xiaozhi_chat_handle_t chat;
    esp_mcp_t *mcp;
    session_tools_handle_t tools;
    session_callback_t callback;
    SemaphoreHandle_t lock;
    SemaphoreHandle_t exited;
    QueueHandle_t commands;
    QueueHandle_t facts;
    atomic_bool closing;
    atomic_bool stop;
    atomic_bool overflow;
    atomic_uint packets;
    atomic_bool callback_active;
    uint32_t attempted_ms;
    uint32_t connected_ms;
    uint32_t network_generation;
    uint32_t registered_ms;
    bool registration_valid, registered_websocket, registered_mqtt;
    bool stopped;
    bool cleanup_ok;
    session_voice_t voice;
    session_dialogue_t dialogue;
    uint32_t shown_sentence, shown_generation;
};
static atomic_bool owner_taken;
static const char *TAG="app_xiaozhi";
static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time()/1000LL); }
static bool elapsed(uint32_t now,uint32_t start,uint32_t interval) { return (uint32_t)(now-start)>=interval; }
static uint32_t tools_turn(void *context)
{
    struct app_xiaozhi *s = context;
    if (!atomic_load(&s->callback_active) || atomic_load(&s->voice.cancel) ||
        atomic_load(&s->stop) || atomic_load(&s->closing)) return 0U;
    /* The local lease lasts through playback drain. TTS stop closes audio
     * admission before that lease ends; cancellation clears it immediately. */
    const uint32_t generation = atomic_load(&s->voice.generation);
    return generation == atomic_load(&s->voice.primed_generation) ? generation : 0U;
}
static esp_err_t dispatch_tools(const char *payload, const char *session, void *context)
{
    struct app_xiaozhi *s = context;
    const esp_err_t error = atomic_load(&s->voice.prompt_active) ?
        session_tools_dispatch_prompt(payload, session, s->tools) :
        session_tools_dispatch(payload, session, s->tools);
    if (error != ESP_OK && atomic_load(&s->callback_active)) atomic_store(&s->overflow, true);
    return error;
}
static void dialogue_event(struct app_xiaozhi *s, esp_xiaozhi_chat_event_t kind, const void *data)
{
    if (!data) return;
    xSemaphoreTake(s->lock,portMAX_DELAY);
    /* Recheck admission under the lock: cancellation clears after an in-flight copy. */
    if (!atomic_load(&s->callback_active) || !atomic_load(&s->voice.accepting) ||
        atomic_load(&s->voice.cancel) || atomic_load(&s->stop) || atomic_load(&s->closing)) goto done;
    const uint32_t generation=atomic_load(&s->voice.generation);
    if (!generation) goto done;
    if (s->dialogue.view.generation!=generation) session_dialogue_reset(&s->dialogue,generation);
    const uint32_t packets=atomic_load(&s->packets);
    if (kind==ESP_XIAOZHI_CHAT_EVENT_CHAT_TEXT) {
        const esp_xiaozhi_chat_text_data_t *text=data;
        if (text->role == ESP_XIAOZHI_CHAT_TEXT_ROLE_USER && !atomic_load(&s->voice.prompt_active))
            session_dialogue_user(&s->dialogue, text->text);
        /* sentence_start already supplies assistant text; do not enqueue twice. */
    } else if (kind==ESP_XIAOZHI_CHAT_EVENT_CHAT_EMOJI) session_dialogue_emotion(&s->dialogue,packets,data);
    else if (kind==ESP_XIAOZHI_CHAT_EVENT_CHAT_TTS_STATE) {
        const esp_xiaozhi_chat_tts_state_t *tts=data;
        if (tts->state==ESP_XIAOZHI_CHAT_TTS_STATE_START) session_dialogue_start(&s->dialogue,packets);
        else if (tts->state==ESP_XIAOZHI_CHAT_TTS_STATE_SENTENCE_START)
            session_dialogue_sentence(&s->dialogue,packets,tts->text);
    }
done:
    xSemaphoreGive(s->lock);
}
static void chat_event(esp_xiaozhi_chat_event_t kind,void *data,void *context)
{
    session_callback_t *c=context;
    struct app_xiaozhi *s=c->owner;
    if (!atomic_load(&s->callback_active)) return;
    if (kind==ESP_XIAOZHI_CHAT_EVENT_CHAT_TTS_STATE) {
        dialogue_event(s,kind,data);
        session_voice_tts(&s->voice,data); return;
    }
    if (kind==ESP_XIAOZHI_CHAT_EVENT_CHAT_TEXT && data) {
        dialogue_event(s,kind,data);
        const esp_xiaozhi_chat_text_data_t *text=data;
        if (text->role==ESP_XIAOZHI_CHAT_TEXT_ROLE_USER && text->text && text->text[0]) {
            if (!atomic_load(&s->voice.prompt_active))
                session_tools_note_user_text(s->tools,atomic_load(&s->voice.generation),text->text);
            session_voice_recognized(&s->voice);
        }
        return;
    }
    if (kind==ESP_XIAOZHI_CHAT_EVENT_CHAT_EMOJI) { dialogue_event(s,kind,data); return; }
    if (kind!=ESP_XIAOZHI_CHAT_EVENT_CHAT_CONNECTED && kind!=ESP_XIAOZHI_CHAT_EVENT_CHAT_DISCONNECTED &&
        kind!=ESP_XIAOZHI_CHAT_EVENT_CHAT_ERROR) return;
    session_fact_t fact={.generation=c->generation,.kind=kind};
    if (kind==ESP_XIAOZHI_CHAT_EVENT_CHAT_ERROR && data)
        fact.error=((const esp_xiaozhi_chat_error_info_t *)data)->code;
    if (xQueueSend(s->facts,&fact,0)!=pdTRUE) atomic_store(&s->overflow,true);
}
static void chat_audio(const uint8_t *data,int length,void *context)
{
    session_callback_t *c=context;
    if (length>0 && atomic_load(&c->owner->callback_active)) {
        atomic_fetch_add(&c->owner->packets,1U);
        session_voice_packet(&c->owner->voice,data,(size_t)length);
    }
}
static esp_err_t close_transport(struct app_xiaozhi *s)
{
    atomic_store(&s->callback_active,false);
    if (!s->chat) return ESP_OK;
    const esp_err_t joined = session_tools_quiesce(s->tools, 10000U);
    if (joined != ESP_OK) return joined;
    const esp_err_t result=esp_xiaozhi_chat_deinit(s->chat);
    /* Patched deinit retains a handle while asynchronous work has not joined. */
    if (result!=ESP_OK) return result;
    s->chat=0;
    if (s->mcp) { (void)esp_mcp_destroy(s->mcp); s->mcp=NULL; }
    xQueueReset(s->facts);
    return result;
}
static esp_err_t teardown(struct app_xiaozhi *s)
{
    atomic_store(&s->callback_active,false);
    session_voice_silence(&s->voice);
    xSemaphoreTake(s->lock,portMAX_DELAY);
    session_dialogue_reset(&s->dialogue,0U);
    xSemaphoreGive(s->lock);
    if (session_voice_active(&s->snapshot)) s->snapshot.voice_state=APP_XIAOZHI_VOICE_CANCELLED;
    return close_transport(s);
}
static void retry(struct app_xiaozhi *s,esp_err_t error)
{
    s->registration_valid=false;
    const bool voice_active=session_voice_active(&s->snapshot);
    /* Preserve the failure state before teardown replaces it with CANCELLED. */
    if (voice_active && s->voice.audio) {
        (void)app_audio_voice_read(s->voice.audio,&s->voice.audio_snapshot);
        ESP_LOGW(TAG,"voice failure: stage=%s error=%ld turn=%lu voice=%u audio=%u audio_error=%u sent=%lu rx=%u tx=%u",
            s->voice.failure_stage ? s->voice.failure_stage : "transport",(long)error,
            (unsigned long)s->snapshot.voice_generation,(unsigned)s->snapshot.voice_state,
            (unsigned)s->voice.audio_snapshot.state,(unsigned)s->voice.audio_snapshot.error,
            (unsigned long)s->snapshot.sent_packets,(unsigned)s->voice.audio_snapshot.rx_queued,
            (unsigned)s->voice.audio_snapshot.tx_queued);
    }
    const esp_err_t close=teardown(s);
    if (voice_active) s->snapshot.voice_state=APP_XIAOZHI_VOICE_FAILED;
    s->snapshot.error=error!=ESP_OK ? error : close;
    s->snapshot.state=APP_XIAOZHI_RETRY;
    if (close!=ESP_OK) {
        s->stopped=true;
        s->snapshot.state=APP_XIAOZHI_ERROR;
        s->snapshot.error=close;
    }
    s->attempted_ms=now_ms();
    s->snapshot.activation_code[0]='\0';
    ESP_LOGW(TAG,"session retry: epoch=%lu error=%ld",(unsigned long)s->snapshot.generation,(long)s->snapshot.error);
}
static esp_err_t start_chat(struct app_xiaozhi *s)
{
    if (s->chat) return ESP_ERR_INVALID_STATE;
    esp_mcp_t *mcp=NULL;
    esp_err_t error=esp_mcp_create(&mcp);
    if (error!=ESP_OK) return error;
    ++s->snapshot.generation;
    if (s->snapshot.generation==0U) ++s->snapshot.generation;
    s->callback=(session_callback_t){.owner=s,.generation=s->snapshot.generation};
    s->config=(esp_xiaozhi_chat_config_t)ESP_XIAOZHI_CHAT_DEFAULT_CONFIG();
    s->config.audio_callback=chat_audio; s->config.audio_callback_ctx=&s->callback;
    s->config.event_callback=chat_event; s->config.event_callback_ctx=&s->callback;
    s->config.has_websocket_config=s->registered_websocket;
    s->config.has_mqtt_config=!s->registered_websocket && s->registered_mqtt;
    s->snapshot.websocket=s->registered_websocket;
    s->config.mcp_engine=mcp;
    /* Ownership transfers only after successful init. */
    s->config.owns_mcp_engine=false;
    if (s->tools) {
        s->config.mcp_dispatch = dispatch_tools;
        s->config.mcp_dispatch_ctx = s;
    }
    error=esp_xiaozhi_chat_init(&s->config,&s->chat);
    if (error!=ESP_OK) { (void)esp_mcp_destroy(mcp); s->chat=0; return error; }
    s->mcp=mcp;
    if (s->tools) {
        error = session_tools_open(s->tools, s->chat, mcp, s->snapshot.generation);
        if (error != ESP_OK) { (void)teardown(s); return error; }
    }
    atomic_store(&s->overflow,false); atomic_store(&s->packets,0U);
    atomic_store(&s->callback_active,true);
    error=esp_xiaozhi_chat_start(s->chat);
    if (error!=ESP_OK) { (void)teardown(s); return error; }
    s->snapshot.state=APP_XIAOZHI_CONNECTING;
    s->connected_ms=now_ms();
    return ESP_OK;
}
static void register_device(struct app_xiaozhi *s)
{
    const uint32_t started=now_ms();
    (void)started; /* Host log fixtures omit formatting arguments. */
    s->registration_valid=false;
    s->snapshot.state=APP_XIAOZHI_REGISTERING;
    s->snapshot.error=0;
    xSemaphoreTake(s->lock,portMAX_DELAY); s->published=s->snapshot; xSemaphoreGive(s->lock);
    ++s->snapshot.attempts;
    memset(&s->info,0,sizeof(s->info));
    esp_err_t error=esp_xiaozhi_chat_get_info(&s->info);
    if (atomic_load(&s->stop) || atomic_load(&s->closing)) goto done;
    if (error!=ESP_OK) { retry(s,error); goto done; }
    if (s->info.has_activation_code || s->info.has_activation_challenge) {
        s->snapshot.state=APP_XIAOZHI_BINDING;
        if (!session_binding_code(s->info.activation_code,s->snapshot.activation_code,
                                  sizeof(s->snapshot.activation_code))) s->snapshot.error=ESP_ERR_INVALID_RESPONSE;
        s->attempted_ms=now_ms();
    } else if (!s->info.has_mqtt_config && !s->info.has_websocket_config) retry(s,ESP_ERR_NOT_FOUND);
    else {
        s->snapshot.activation_code[0]='\0';
        s->registered_websocket=s->info.has_websocket_config;
        s->registered_mqtt=s->info.has_mqtt_config;
        s->registration_valid=true; s->registered_ms=now_ms();
        ESP_LOGI(TAG,"registration ready: elapsed_ms=%lu",(unsigned long)(uint32_t)(s->registered_ms-started));
        error=start_chat(s);
        if (error!=ESP_OK) retry(s,error);
    }
done:
    (void)esp_xiaozhi_chat_free_info(&s->info);
    memset(&s->info,0,sizeof(s->info));
}
static void check_link(struct app_xiaozhi *s)
{
    if (!s->chat || (s->snapshot.state!=APP_XIAOZHI_READY && s->snapshot.state!=APP_XIAOZHI_CHECKED)) return;
    s->snapshot.state=APP_XIAOZHI_CHECKING;
    xSemaphoreTake(s->lock,portMAX_DELAY); s->published=s->snapshot; xSemaphoreGive(s->lock);
    const esp_xiaozhi_chat_audio_t uplink={.format="opus",.sample_rate=16000,.channels=1,.frame_duration=60};
    esp_err_t error=esp_xiaozhi_chat_open_audio_channel(s->chat,&uplink,NULL,0);
    if (error==ESP_OK) error=esp_xiaozhi_chat_get_audio_params(s->chat,&s->audio);
    if (error==ESP_OK && !session_audio_supported(s->audio.sample_rate,s->audio.frame_duration,s->audio.channels))
        error=ESP_ERR_NOT_SUPPORTED;
    if (error==ESP_OK) {
        s->snapshot.sample_rate=s->audio.sample_rate;
        s->snapshot.frame_ms=s->audio.frame_duration;
        ++s->snapshot.link_checks;
        /* Keep the negotiated protocol session until STOP/disconnect. Closing
         * sends goodbye; it can cause the server to close this WebSocket. */
    }
    if (error==ESP_OK) {
        s->snapshot.state=APP_XIAOZHI_CHECKED;
        /* A completed reconnect retires the failed old turn. Otherwise Home
         * keeps showing its retry caption after the transport is healthy. */
        if(s->snapshot.voice_state==APP_XIAOZHI_VOICE_FAILED)
            s->snapshot.voice_state=APP_XIAOZHI_VOICE_CANCELLED;
        s->snapshot.error=0;
        ESP_LOGI(TAG,"hello verified: epoch=%lu rate=%lu frame_ms=%lu count=%lu",
                 (unsigned long)s->snapshot.generation,(unsigned long)s->snapshot.sample_rate,
                 (unsigned long)s->snapshot.frame_ms,(unsigned long)s->snapshot.link_checks);
    } else retry(s,error);
}
static void worker(void *context)
{
    struct app_xiaozhi *s=context;
    session_nvs_register();
    for (;;) {
        if (atomic_load(&s->closing)) break;
        if (atomic_exchange(&s->stop,false)) {
            atomic_store(&s->voice.cancel,false);
            s->stopped=true;
            s->snapshot.error=teardown(s);
            s->snapshot.state=s->snapshot.error==ESP_OK ? APP_XIAOZHI_STOPPED : APP_XIAOZHI_ERROR;
            xQueueReset(s->commands);
        }
        if (atomic_exchange(&s->voice.cancel,false)) {
            /* A cancelled untagged wire stream is retired before another turn. */
            if (s->chat && session_voice_active(&s->snapshot))
                (void)esp_xiaozhi_chat_send_abort_speaking(s->chat,ESP_XIAOZHI_CHAT_ABORT_SPEAKING_REASON_STOP_LISTENING);
            s->snapshot.error=teardown(s);
            s->stopped=s->snapshot.error!=ESP_OK;
            s->snapshot.state=s->stopped ? APP_XIAOZHI_ERROR : APP_XIAOZHI_STANDBY;
            s->snapshot.voice_state=APP_XIAOZHI_VOICE_CANCELLED;
            xQueueReset(s->commands);
        }
        app_network_read(s->network,&s->network_snapshot);
        session_command_t command;
        if (xQueueReceive(s->commands,&command,0)==pdTRUE) {
            if (command.prompt && (atomic_load(&s->voice.cancel) || atomic_load(&s->stop) ||
                command.generation!=atomic_load(&s->voice.primed_generation))) goto publish;
            const app_xiaozhi_action_t action = command.action;
            if (action==APP_XIAOZHI_VOICE_START || action==APP_XIAOZHI_VOICE_FINISH) {
                if (action==APP_XIAOZHI_VOICE_START && s->network_snapshot.online && s->network_snapshot.clock_ready) {
                    if (s->snapshot.state==APP_XIAOZHI_ERROR) {
                        const esp_err_t closed=teardown(s);
                        if (closed!=ESP_OK) {
                            s->snapshot.error=closed; s->snapshot.voice_state=APP_XIAOZHI_VOICE_FAILED;
                            goto publish;
                        }
                        s->snapshot.state=APP_XIAOZHI_OFFLINE;
                    }
                    s->stopped=false;
                    if (s->snapshot.state==APP_XIAOZHI_STANDBY || s->snapshot.state==APP_XIAOZHI_STOPPED)
                        s->snapshot.state=APP_XIAOZHI_OFFLINE;
                    if (command.prompt)
                        session_voice_prompt(&s->voice, &s->snapshot, command.prompt, now_ms());
                    else
                        session_voice_action(&s->voice, &s->snapshot, action, now_ms());
                } else if (action==APP_XIAOZHI_VOICE_START) {
                    session_voice_silence(&s->voice);
                    s->snapshot.voice_state=APP_XIAOZHI_VOICE_FAILED; s->snapshot.error=ESP_ERR_INVALID_STATE;
                } else if (action==APP_XIAOZHI_VOICE_FINISH)
                    session_voice_action(&s->voice,&s->snapshot,action,now_ms());
            } else if (action==APP_XIAOZHI_RECONNECT) {
                s->registration_valid=false;
                const esp_err_t closed=teardown(s);
                s->stopped=closed!=ESP_OK;
                s->snapshot.error=closed;
                s->snapshot.state=s->stopped ? APP_XIAOZHI_ERROR : APP_XIAOZHI_OFFLINE;
            } else if (!s->stopped) {
                if (s->snapshot.state==APP_XIAOZHI_STANDBY) s->snapshot.state=APP_XIAOZHI_OFFLINE;
                else if (!session_voice_active(&s->snapshot)) check_link(s);
            }
        }
        if (!s->stopped) {
            if (!s->network_snapshot.online || !s->network_snapshot.clock_ready) {
                s->registration_valid=false;
                if (s->chat) s->snapshot.error=teardown(s);
                s->stopped=s->chat!=0;
                s->snapshot.state=s->stopped ? APP_XIAOZHI_ERROR : APP_XIAOZHI_OFFLINE;
                s->snapshot.activation_code[0]='\0';
            } else {
                const uint32_t now=now_ms();
                if (s->network_generation!=s->network_snapshot.generation) {
                    s->registration_valid=false;
                    const esp_err_t closed=s->chat ? teardown(s) : ESP_OK;
                    if (closed!=ESP_OK) {
                        s->stopped=true; s->snapshot.error=closed;
                        s->snapshot.state=APP_XIAOZHI_ERROR;
                        goto publish;
                    }
                    s->network_generation=s->network_snapshot.generation;
                    s->snapshot.state=APP_XIAOZHI_OFFLINE;
                }
                if (s->snapshot.state==APP_XIAOZHI_OFFLINE ||
                    ((s->snapshot.state==APP_XIAOZHI_BINDING || s->snapshot.state==APP_XIAOZHI_RETRY) &&
                     elapsed(now,s->attempted_ms,SESSION_REGISTER_INTERVAL_MS))) {
                    if (s->registration_valid && !elapsed(now,s->registered_ms,REGISTRATION_CACHE_MS)) {
                        ESP_LOGI(TAG,"reuse registration: age_ms=%lu",(unsigned long)(uint32_t)(now-s->registered_ms));
                        const esp_err_t error=start_chat(s);
                        if (error!=ESP_OK) retry(s,error);
                    } else register_device(s);
                }
                session_fact_t fact;
                bool connected=false,disconnected=false,failed=false;
                esp_err_t event_error=ESP_FAIL;
                while (xQueueReceive(s->facts,&fact,0)==pdTRUE) {
                    if (!session_event_current(s->snapshot.generation,fact.generation)) continue;
                    if (fact.kind==ESP_XIAOZHI_CHAT_EVENT_CHAT_ERROR) {
                        failed=true; event_error=fact.error!=ESP_OK ? fact.error : ESP_FAIL;
                    } else if (fact.kind==ESP_XIAOZHI_CHAT_EVENT_CHAT_DISCONNECTED) disconnected=true;
                    else if (fact.kind==ESP_XIAOZHI_CHAT_EVENT_CHAT_CONNECTED) connected=true;
                }
                /* An error in the same callback batch wins over an idle close. */
                if (failed) retry(s,event_error);
                else if (disconnected) {
                    if (s->snapshot.state==APP_XIAOZHI_CHECKED &&
                        (!session_voice_active(&s->snapshot) || (s->voice.requested && !s->voice.begun))) {
                        /* Only an idle verified connection may become standby. */
                        const bool local=s->voice.requested && !s->voice.begun;
                        const esp_err_t closed=local ? close_transport(s) : teardown(s);
                        s->snapshot.error=closed;
                        s->stopped=closed!=ESP_OK;
                        s->snapshot.state=s->stopped ? APP_XIAOZHI_ERROR : APP_XIAOZHI_STANDBY;
                        if (!s->stopped && local) s->snapshot.state=APP_XIAOZHI_OFFLINE;
                        ESP_LOGI(TAG,"session standby: epoch=%lu cleanup=%ld",
                                 (unsigned long)s->snapshot.generation,(long)closed);
                    } else retry(s,ESP_FAIL);
                } else if (connected && s->snapshot.state==APP_XIAOZHI_CONNECTING) {
                        s->snapshot.state=APP_XIAOZHI_READY; s->snapshot.error=0;
                        ESP_LOGI(TAG,"transport ready: epoch=%lu ws=%d elapsed_ms=%lu",(unsigned long)s->snapshot.generation,
                                 s->snapshot.websocket,(unsigned long)(uint32_t)(now_ms()-s->connected_ms));
                        /* Negotiate once before any microphone request. */
                        check_link(s);
                }
                if (atomic_exchange(&s->overflow,false)) retry(s,ESP_ERR_NO_MEM);
                /* Registration and teardown can block. Sample after them: an older
                 * tick minus the new connection tick wraps and expires immediately. */
                if (s->snapshot.state==APP_XIAOZHI_CONNECTING) {
                    const uint32_t connect_now=now_ms();
                    if (elapsed(connect_now,s->connected_ms,SESSION_CONNECT_TIMEOUT_MS)) {
                        ESP_LOGW(TAG,"transport timeout: epoch=%lu elapsed_ms=%lu",
                                 (unsigned long)s->snapshot.generation,
                                 (unsigned long)(uint32_t)(connect_now-s->connected_ms));
                        retry(s,ESP_ERR_TIMEOUT);
                    }
                }
                if (!atomic_load(&s->voice.cancel) && !atomic_load(&s->stop) && !atomic_load(&s->closing)) {
                    s->voice.handoff_generation=session_tools_handoff(s->tools);
                    const esp_err_t voice_error=session_voice_step(&s->voice,s->chat,&s->snapshot,now_ms());
                    if (voice_error!=ESP_OK) retry(s,voice_error);
                }
            }
        }
publish:
        s->snapshot.received_packets=atomic_load(&s->packets);
        session_tools_read(s->tools, &s->snapshot);
        xSemaphoreTake(s->lock,portMAX_DELAY);
        if (session_voice_active(&s->snapshot) && !atomic_load(&s->voice.cancel) &&
            !atomic_load(&s->stop) && !atomic_load(&s->closing)) {
            if (s->dialogue.view.generation!=s->snapshot.voice_generation)
                session_dialogue_reset(&s->dialogue,s->snapshot.voice_generation);
            session_dialogue_present(&s->dialogue,s->snapshot.voice_generation,s->snapshot.played_samples,
                s->snapshot.sample_rate,s->snapshot.frame_ms,
                s->snapshot.voice_state==APP_XIAOZHI_VOICE_SPEAKING || s->snapshot.voice_state==APP_XIAOZHI_VOICE_DRAINING);
        }
        s->published=s->snapshot;
        const uint32_t caption_generation=s->dialogue.view.generation;
        const uint32_t caption_sentence=s->dialogue.view.sentence;
        const uint32_t caption_offset=s->dialogue.view.sentence_packet;
        const uint32_t caption_drops=s->dialogue.view.dropped_cues;
        (void)caption_offset; (void)caption_drops; /* Host logging fixtures omit arguments. */
        xSemaphoreGive(s->lock);
        if (caption_sentence && (s->shown_sentence!=caption_sentence || s->shown_generation!=caption_generation)) {
            s->shown_sentence=caption_sentence; s->shown_generation=caption_generation;
            ESP_LOGI("app_caption","turn=%lu sentence=%lu packet=%lu played=%lu dropped=%lu",
                (unsigned long)caption_generation,(unsigned long)caption_sentence,(unsigned long)caption_offset,
                (unsigned long)s->snapshot.played_samples,(unsigned long)caption_drops);
        }
        vTaskDelay(pdMS_TO_TICKS(20U));
    }
    s->cleanup_ok=teardown(s)==ESP_OK;
    xSemaphoreGive(s->exited); vTaskDelete(NULL);
}
app_xiaozhi_result_t app_xiaozhi_create(app_network_handle_t network,app_xiaozhi_handle_t *out)
{
    return app_xiaozhi_create_with_audio(network,NULL,out);
}
app_xiaozhi_result_t app_xiaozhi_create_with_audio(app_network_handle_t network,app_audio_handle_t audio,
                                                 app_xiaozhi_handle_t *out)
{
    return app_xiaozhi_create_with_photo(network, audio, NULL, NULL, out);
}
app_xiaozhi_result_t app_xiaozhi_create_with_photo(app_network_handle_t network, app_audio_handle_t audio,
    app_xiaozhi_photo_sink_t sink, void *context, app_xiaozhi_handle_t *out)
{
    const app_xiaozhi_tools_t tools = {.photo = sink, .context = context};
    return app_xiaozhi_create_with_tools(network, audio, &tools, out);
}
app_xiaozhi_result_t app_xiaozhi_create_with_tools(app_network_handle_t network, app_audio_handle_t audio,
    const app_xiaozhi_tools_t *tools, app_xiaozhi_handle_t *out)
{
    if (!network || !out || *out) return APP_XIAOZHI_ARGUMENT;
    if (atomic_exchange(&owner_taken,true)) return APP_XIAOZHI_BUSY;
    struct app_xiaozhi *s=calloc(1,sizeof(*s));
    if (!s) { atomic_store(&owner_taken,false); return APP_XIAOZHI_MEMORY; }
    s->network=network;
    session_voice_init(&s->voice,audio);
    session_dialogue_reset(&s->dialogue,0U);
    atomic_init(&s->closing,false); atomic_init(&s->stop,false); atomic_init(&s->overflow,false);
    atomic_init(&s->packets,0U); atomic_init(&s->callback_active,false);
    s->lock=xSemaphoreCreateMutex(); s->exited=xSemaphoreCreateBinary();
    s->commands=xQueueCreate(1,sizeof(session_command_t));
    s->facts=xQueueCreate(8,sizeof(session_fact_t));
    const esp_err_t tools_error = audio ?
        session_tools_create(tools_turn, s, tools, &s->tools) : ESP_OK;
    if (!s->lock || !s->exited || !s->commands || !s->facts || tools_error != ESP_OK ||
        xTaskCreate(worker,"ab_xiaozhi",12288,s,2,NULL)!=pdPASS) {
        (void)session_tools_destroy(&s->tools);
        if (s->lock) vSemaphoreDelete(s->lock);
        if (s->exited) vSemaphoreDelete(s->exited);
        if (s->commands) vQueueDelete(s->commands);
        if (s->facts) vQueueDelete(s->facts);
        free(s); atomic_store(&owner_taken,false); return APP_XIAOZHI_MEMORY;
    }
    *out=s; return APP_XIAOZHI_OK;
}
app_xiaozhi_result_t app_xiaozhi_post(app_xiaozhi_handle_t s,app_xiaozhi_action_t action)
{
    const session_command_t command={.action=action};
    if (!s || action>APP_XIAOZHI_VOICE_CANCEL || (int)action<0) return APP_XIAOZHI_ARGUMENT;
    if (atomic_load(&s->closing)) return APP_XIAOZHI_BUSY;
    if (action==APP_XIAOZHI_STOP || action==APP_XIAOZHI_VOICE_CANCEL) {
        if (action==APP_XIAOZHI_STOP) atomic_store(&s->stop,true);
        else atomic_store(&s->voice.cancel,true);
        session_voice_cancel_local(&s->voice);
        xSemaphoreTake(s->lock,portMAX_DELAY);
        session_dialogue_reset(&s->dialogue,0U);
        xSemaphoreGive(s->lock);
        return APP_XIAOZHI_OK;
    }
    if (action==APP_XIAOZHI_VOICE_START && s->voice.audio) {
        /* This is a mailbox-only path: capture can start even while the network
         * owner is synchronously negotiating TLS/hello. No codec work here. */
        if (atomic_load(&s->voice.cancel) || atomic_load(&s->stop)) return APP_XIAOZHI_BUSY;
        xSemaphoreTake(s->lock,portMAX_DELAY);
        const bool active=session_voice_active(&s->published);
        const app_audio_result_t result=active ? APP_AUDIO_BUSY : session_voice_prime(&s->voice,now_ms());
        xSemaphoreGive(s->lock);
        if (result!=APP_AUDIO_OK) return APP_XIAOZHI_BUSY;
        if (xQueueSend(s->commands,&command,0)==pdTRUE) return APP_XIAOZHI_OK;
        session_voice_cancel_local(&s->voice);
        return APP_XIAOZHI_BUSY;
    }
    return xQueueSend(s->commands,&command,0)==pdTRUE ? APP_XIAOZHI_OK : APP_XIAOZHI_BUSY;
}
app_xiaozhi_result_t app_xiaozhi_prompt(app_xiaozhi_handle_t s,
                                       const app_xiaozhi_prompt_t *prompt, uint32_t *generation)
{
    if (!s || !generation || !session_voice_prompt_valid(prompt))
        return APP_XIAOZHI_ARGUMENT;
    if (atomic_load(&s->closing) || atomic_load(&s->voice.cancel) || atomic_load(&s->stop))
        return APP_XIAOZHI_BUSY;
    xSemaphoreTake(s->lock,portMAX_DELAY);
    app_xiaozhi_result_t result=APP_XIAOZHI_BUSY;
    if (!atomic_load(&s->closing) && !atomic_load(&s->voice.cancel) && !atomic_load(&s->stop) &&
        !session_voice_active(&s->published) &&
        session_voice_prime_reply(&s->voice,now_ms())==APP_AUDIO_OK) {
        const session_command_t command = {.action = APP_XIAOZHI_VOICE_START, .prompt = prompt,
            .generation = atomic_load(&s->voice.primed_generation)};
        if (xQueueSend(s->commands,&command,0)==pdTRUE) {
            *generation=atomic_load(&s->voice.primed_generation); result=APP_XIAOZHI_OK;
        } else session_voice_cancel_local(&s->voice);
    }
    xSemaphoreGive(s->lock);
    return result;
}
app_xiaozhi_result_t app_xiaozhi_read_dialogue(app_xiaozhi_handle_t s,app_xiaozhi_dialogue_t *out)
{
    if (!s || !out) return APP_XIAOZHI_ARGUMENT;
    xSemaphoreTake(s->lock,portMAX_DELAY); *out=s->dialogue.view; xSemaphoreGive(s->lock);
    return APP_XIAOZHI_OK;
}
void app_xiaozhi_service_time(app_xiaozhi_handle_t s, app_voice_time_apply_t apply, void *context)
{
    if (s) session_tools_service_time(s->tools,apply,context);
}
void app_xiaozhi_service_device(app_xiaozhi_handle_t s, app_voice_device_apply_t apply, void *context)
{
    if (s) session_tools_service_device(s->tools,apply,context);
}
app_xiaozhi_result_t app_xiaozhi_read(app_xiaozhi_handle_t s,app_xiaozhi_snapshot_t *out)
{
    if (!s || !out) return APP_XIAOZHI_ARGUMENT;
    xSemaphoreTake(s->lock,portMAX_DELAY); *out=s->published; xSemaphoreGive(s->lock);
    const uint32_t local=atomic_load(&s->voice.primed_generation);
    if (local && (out->voice_state<APP_XIAOZHI_VOICE_SENDING || out->voice_state>APP_XIAOZHI_VOICE_DRAINING)) {
        app_audio_voice_snapshot_t audio;
        /* Bounded synchronized snapshot; no audio or network I/O. */
        if (app_audio_voice_read(s->voice.audio,&audio)==APP_AUDIO_OK && audio.generation==local) {
            if (audio.state==APP_AUDIO_VOICE_ERROR) out->voice_state=APP_XIAOZHI_VOICE_FAILED;
            else if (audio.pending) out->voice_state=APP_XIAOZHI_VOICE_PREPARING;
            else if (audio.state==APP_AUDIO_VOICE_LISTENING) out->voice_state=APP_XIAOZHI_VOICE_LISTENING;
            else if (audio.state==APP_AUDIO_VOICE_WAITING) out->voice_state=APP_XIAOZHI_VOICE_PREPARING;
            out->voice_generation=local;
        }
    }
    return APP_XIAOZHI_OK;
}
app_xiaozhi_result_t app_xiaozhi_destroy(app_xiaozhi_handle_t *handle)
{
    if (!handle) return APP_XIAOZHI_ARGUMENT;
    struct app_xiaozhi *s=*handle;
    if (!s) return APP_XIAOZHI_OK;
    atomic_store(&s->closing,true);
    if (xSemaphoreTake(s->exited,pdMS_TO_TICKS(15000U))!=pdTRUE) return APP_XIAOZHI_TIMEOUT;
    if (!s->cleanup_ok && teardown(s)!=ESP_OK) { xSemaphoreGive(s->exited); return APP_XIAOZHI_IO; }
    if (session_tools_destroy(&s->tools) != ESP_OK) { xSemaphoreGive(s->exited); return APP_XIAOZHI_TIMEOUT; }
    vQueueDelete(s->commands); vQueueDelete(s->facts);
    vSemaphoreDelete(s->lock); vSemaphoreDelete(s->exited);
    free(s); *handle=NULL; atomic_store(&owner_taken,false); return APP_XIAOZHI_OK;
}
