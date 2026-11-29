// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Single-thread deterministic fixtures; production worker is compiled unchanged. */
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL (-1)
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_INVALID_SIZE 0x104
#define ESP_ERR_NOT_FOUND 0x105
#define ESP_ERR_NOT_SUPPORTED 0x106
#define ESP_ERR_TIMEOUT 0x107
#define ESP_ERR_NOT_FINISHED 0x10c
#define ESP_ERR_INVALID_RESPONSE 0x108
#define ESP_LOGI(tag, ...) ((void)(tag))
#define ESP_LOGW(tag, ...) ((void)(tag))
int64_t esp_timer_get_time(void);

typedef void *SemaphoreHandle_t;
typedef struct host_queue *QueueHandle_t;
typedef uint32_t TickType_t;
#define pdTRUE 1
#define pdPASS 1
#define portMAX_DELAY UINT32_MAX
#define pdMS_TO_TICKS(ms) (ms)
SemaphoreHandle_t xSemaphoreCreateMutex(void);
SemaphoreHandle_t xSemaphoreCreateBinary(void);
int xSemaphoreTake(SemaphoreHandle_t semaphore,TickType_t timeout);
int xSemaphoreGive(SemaphoreHandle_t semaphore);
void vSemaphoreDelete(SemaphoreHandle_t semaphore);
QueueHandle_t xQueueCreate(unsigned capacity,unsigned item_size);
int xQueueSend(QueueHandle_t queue,const void *item,TickType_t timeout);
int xQueueReceive(QueueHandle_t queue,void *out,TickType_t timeout);
void xQueueReset(QueueHandle_t queue);
void vQueueDelete(QueueHandle_t queue);
int xTaskCreate(void (*entry)(void *),const char *name,unsigned stack,
                void *context,unsigned priority,void *task);
void vTaskDelay(TickType_t ticks);
void vTaskDelete(void *task);

typedef void *esp_xiaozhi_chat_handle_t;
typedef struct host_mcp esp_mcp_t;
typedef enum {
    ESP_XIAOZHI_CHAT_EVENT_CHAT_CONNECTED,
    ESP_XIAOZHI_CHAT_EVENT_CHAT_DISCONNECTED,
    ESP_XIAOZHI_CHAT_EVENT_CHAT_ERROR,
    ESP_XIAOZHI_CHAT_EVENT_CHAT_TTS_STATE,
    ESP_XIAOZHI_CHAT_EVENT_CHAT_TEXT,
    ESP_XIAOZHI_CHAT_EVENT_CHAT_EMOJI
} esp_xiaozhi_chat_event_t;
typedef enum { ESP_XIAOZHI_CHAT_TTS_STATE_START, ESP_XIAOZHI_CHAT_TTS_STATE_STOP,
               ESP_XIAOZHI_CHAT_TTS_STATE_SENTENCE_START } esp_xiaozhi_chat_tts_state_kind_t;
typedef struct { esp_xiaozhi_chat_tts_state_kind_t state; const char *text; } esp_xiaozhi_chat_tts_state_t;
#define ESP_XIAOZHI_CHAT_LISTENING_MODE_MANUAL 2
#define ESP_XIAOZHI_CHAT_LISTENING_MODE_AUTO 1
#define ESP_XIAOZHI_CHAT_TEXT_ROLE_USER 0
typedef struct { int role; const char *text; } esp_xiaozhi_chat_text_data_t;
#define ESP_XIAOZHI_CHAT_ABORT_SPEAKING_REASON_STOP_LISTENING 1
typedef int esp_xiaozhi_chat_abort_speaking_reason_t;
typedef struct { esp_err_t code; const char *source; } esp_xiaozhi_chat_error_info_t;
typedef struct {
    const char *format;
    uint32_t sample_rate,channels,frame_duration;
} esp_xiaozhi_chat_audio_t;
typedef struct {
    void (*audio_callback)(const uint8_t *,int,void *);
    void *audio_callback_ctx;
    void (*event_callback)(esp_xiaozhi_chat_event_t,void *,void *);
    void *event_callback_ctx;
    bool has_websocket_config,has_mqtt_config,owns_mcp_engine;
    esp_mcp_t *mcp_engine;
    esp_err_t (*mcp_dispatch)(const char *, const char *, void *);
    void *mcp_dispatch_ctx;
} esp_xiaozhi_chat_config_t;
#define ESP_XIAOZHI_CHAT_DEFAULT_CONFIG() {0}
esp_err_t esp_mcp_create(esp_mcp_t **out);
esp_err_t esp_mcp_destroy(esp_mcp_t *mcp);
esp_err_t esp_xiaozhi_chat_init(esp_xiaozhi_chat_config_t *config,esp_xiaozhi_chat_handle_t *out);
esp_err_t esp_xiaozhi_chat_start(esp_xiaozhi_chat_handle_t chat);
esp_err_t esp_xiaozhi_chat_deinit(esp_xiaozhi_chat_handle_t chat);
esp_err_t esp_xiaozhi_chat_process_mcp(esp_xiaozhi_chat_handle_t chat, const char *payload, const char *session);
esp_err_t esp_xiaozhi_chat_get_vision_explain(esp_xiaozhi_chat_handle_t chat,
    char *url,size_t url_size,char *token,size_t token_size);
esp_err_t esp_xiaozhi_chat_open_audio_channel(esp_xiaozhi_chat_handle_t chat,
                                            const esp_xiaozhi_chat_audio_t *audio,const void *data,int size);
esp_err_t esp_xiaozhi_chat_get_audio_params(esp_xiaozhi_chat_handle_t chat,esp_xiaozhi_chat_audio_t *out);
esp_err_t esp_xiaozhi_chat_close_audio_channel(esp_xiaozhi_chat_handle_t chat);
esp_err_t esp_xiaozhi_chat_send_start_listening(esp_xiaozhi_chat_handle_t chat,int mode);
esp_err_t esp_xiaozhi_chat_send_wake_word(esp_xiaozhi_chat_handle_t chat,const char *text);
esp_err_t esp_xiaozhi_chat_send_stop_listening(esp_xiaozhi_chat_handle_t chat);
esp_err_t esp_xiaozhi_chat_send_audio_data(esp_xiaozhi_chat_handle_t chat,const char *data,size_t size);
esp_err_t esp_xiaozhi_chat_send_abort_speaking(esp_xiaozhi_chat_handle_t chat,esp_xiaozhi_chat_abort_speaking_reason_t reason);
