// SPDX-License-Identifier: Apache-2.0
#include "session_voice.h"
#include "esp_log.h"
#include <string.h>

#define PREPARE_TIMEOUT_MS APP_AUDIO_VOICE_LOCAL_WAIT_MS
#define REPLY_TIMEOUT_MS 45000U
#define PROMPT_REPLY_TIMEOUT_MS 8000U
#define PROMPT_UPLOAD_TIMEOUT_MS 9000U
#define PROMPT_MAX_PACKETS 100U
#define PROMPT_MAX_BYTES 16384U
#define PLAYBACK_STALL_MS 20000U
#define MAX_REPLY_MS 180000U
#define UPLINK_BATCH 4U
#define RELISTEN_SETTLE_MS 200U

static esp_err_t failed(session_voice_t *s, const char *stage, esp_err_t error)
{
    s->failure_stage = stage;
    return error;
}

void session_voice_init(session_voice_t *s, app_audio_handle_t audio)
{
    s->audio = audio;
    s->failure_stage = NULL;
    s->handoff_generation=0U;
    atomic_init(&s->accepting, false); atomic_init(&s->reply_started, false);
    atomic_init(&s->reply_ended, false); atomic_init(&s->cancel, false);
    atomic_init(&s->speech_ended, false);
    atomic_init(&s->prompt_active, false);
    atomic_init(&s->callback_error, 0); atomic_init(&s->generation, 0U);
    atomic_init(&s->serial, 0U); atomic_init(&s->primed_generation, 0U); atomic_init(&s->primed_ms, 0U);
}

static app_audio_result_t prime(session_voice_t *s, uint32_t now, bool receive_first)
{
    if (!s->audio) return APP_AUDIO_INVALID_STATE;
    uint32_t empty = 0U;
    uint32_t generation = atomic_fetch_add(&s->serial, 1U) + 1U;
    if (!generation) generation = atomic_fetch_add(&s->serial, 1U) + 1U;
    if (!atomic_compare_exchange_strong(&s->primed_generation, &empty, generation)) return APP_AUDIO_BUSY;
    atomic_store(&s->primed_ms, now);
    const app_audio_result_t result = receive_first ? app_audio_voice_prepare_reply(s->audio, generation)
                                                  : app_audio_voice_prepare(s->audio, generation);
    if (result != APP_AUDIO_OK) atomic_store(&s->primed_generation, 0U);
    return result;
}

app_audio_result_t session_voice_prime(session_voice_t *s, uint32_t now)
{
    return prime(s, now, false);
}

app_audio_result_t session_voice_prime_reply(session_voice_t *s, uint32_t now)
{
    return prime(s, now, true);
}

void session_voice_cancel_local(session_voice_t *s)
{
    atomic_store(&s->accepting, false);
    const uint32_t local = atomic_exchange(&s->primed_generation, 0U);
    const uint32_t wire = atomic_load(&s->generation);
    if (s->audio && local) (void)app_audio_voice_cancel(s->audio, local);
    if (s->audio && wire && wire != local) (void)app_audio_voice_cancel(s->audio, wire);
}

bool session_voice_active(const app_xiaozhi_snapshot_t *snapshot)
{
    return snapshot->voice_state >= APP_XIAOZHI_VOICE_PREPARING &&
           snapshot->voice_state <= APP_XIAOZHI_VOICE_DRAINING;
}

void session_voice_silence(session_voice_t *s)
{
    session_voice_cancel_local(s);
    s->requested = s->begun = s->resuming = false;
    s->prompt = NULL;
    atomic_store(&s->prompt_active, false);
}

void session_voice_action(session_voice_t *s, app_xiaozhi_snapshot_t *snapshot,
                          app_xiaozhi_action_t action, uint32_t now)
{
    if (action == APP_XIAOZHI_VOICE_START && !session_voice_active(snapshot)) {
        s->prompt = NULL;
        atomic_store(&s->prompt_active, false);
        s->failure_stage = NULL;
        if (!atomic_load(&s->primed_generation) && session_voice_prime(s, now) != APP_AUDIO_OK) {
            snapshot->voice_state = APP_XIAOZHI_VOICE_FAILED; snapshot->error = ESP_ERR_INVALID_STATE;
            return;
        }
        s->requested = true; s->begun = s->stopped_listening = false;
        s->changed_ms = s->requested_ms = atomic_load(&s->primed_ms); s->resuming = false;
        snapshot->voice_generation = atomic_load(&s->primed_generation);
        snapshot->voice_state = APP_XIAOZHI_VOICE_PREPARING; snapshot->error = 0;
    } else if (action == APP_XIAOZHI_VOICE_FINISH &&
               snapshot->voice_state == APP_XIAOZHI_VOICE_LISTENING) {
        if (app_audio_voice_finish(s->audio, atomic_load(&s->generation)) == APP_AUDIO_OK)
            snapshot->voice_state = APP_XIAOZHI_VOICE_SENDING;
    }
}

static size_t prompt_packet_size(const uint8_t *header)
{
    return (size_t)header[0] | ((size_t)header[1] << 8);
}

bool session_voice_prompt_valid(const app_xiaozhi_prompt_t *prompt)
{
    if (!prompt || !prompt->data || prompt->size < 3U || prompt->size > PROMPT_MAX_BYTES)
        return false;
    size_t offset = 0U;
    unsigned packets = 0U;
    while (offset < prompt->size) {
        if (prompt->size - offset < 2U || ++packets > PROMPT_MAX_PACKETS) return false;
        const size_t size = prompt_packet_size(prompt->data + offset);
        offset += 2U;
        if (!size || size > APP_OPUS_PACKET_BYTES || size > prompt->size - offset) return false;
        offset += size;
    }
    return true;
}

void session_voice_prompt(session_voice_t *s, app_xiaozhi_snapshot_t *snapshot,
                          const app_xiaozhi_prompt_t *prompt, uint32_t now)
{
    if (session_voice_active(snapshot) || !atomic_load(&s->primed_generation)) return;
    session_voice_action(s, snapshot, APP_XIAOZHI_VOICE_START, now);
    if (snapshot->voice_state != APP_XIAOZHI_VOICE_PREPARING) return;
    s->prompt = prompt;
    s->prompt_offset = 0U;
    atomic_store(&s->prompt_active, true);
}

void session_voice_recognized(session_voice_t *s)
{
    if (!atomic_load(&s->accepting)) return;
    if (!atomic_exchange(&s->speech_ended, true) && !atomic_load(&s->prompt_active)) {
        const app_audio_result_t result = app_audio_voice_finish(s->audio, atomic_load(&s->generation));
        if (result != APP_AUDIO_OK) atomic_store(&s->callback_error, ESP_ERR_INVALID_RESPONSE);
    }
}

void session_voice_tts(session_voice_t *s, const esp_xiaozhi_chat_tts_state_t *event)
{
    if (!event || !atomic_load(&s->accepting)) return;
    const uint32_t generation = atomic_load(&s->generation);
    app_audio_result_t result = APP_AUDIO_OK;
    if (event->state == ESP_XIAOZHI_CHAT_TTS_STATE_START) {
        atomic_store(&s->speech_ended, true);
        if (!atomic_exchange(&s->reply_started, true)) result = app_audio_voice_reply(s->audio, generation, false);
    } else if (event->state == ESP_XIAOZHI_CHAT_TTS_STATE_STOP && atomic_load(&s->reply_started)) {
        result = app_audio_voice_reply(s->audio, generation, true);
        atomic_store(&s->reply_ended, true);
        atomic_store(&s->accepting, false);
    }
    if (result != APP_AUDIO_OK && atomic_load(&s->generation) == generation)
        atomic_store(&s->callback_error, ESP_ERR_INVALID_RESPONSE);
}

void session_voice_packet(session_voice_t *s, const uint8_t *data, size_t size)
{
    if (!atomic_load(&s->accepting) || !atomic_load(&s->reply_started)) return;
    const uint32_t generation = atomic_load(&s->generation);
    const app_audio_result_t result = app_audio_voice_push(s->audio, generation, data, size);
    if (result != APP_AUDIO_OK && atomic_load(&s->accepting) && atomic_load(&s->generation) == generation)
        atomic_store(&s->callback_error, result == APP_AUDIO_FULL ? ESP_ERR_NO_MEM : ESP_ERR_INVALID_RESPONSE);
}

static esp_err_t begin(session_voice_t *s, esp_xiaozhi_chat_handle_t chat,
                        app_xiaozhi_snapshot_t *snapshot, uint32_t now)
{
    if (!s->audio || !snapshot->websocket) return failed(s, "transport_format", ESP_ERR_NOT_SUPPORTED);
    /* WebSocket preserves TTS start/audio/stop order; UDP reorder needs its own gate. */
    const uint32_t generation = atomic_load(&s->primed_generation);
    if (!generation) return failed(s, "local_lease", ESP_ERR_INVALID_STATE);
    atomic_store(&s->generation, generation);
    atomic_store(&s->reply_started, false); atomic_store(&s->reply_ended, false);
    atomic_store(&s->callback_error, 0); atomic_store(&s->accepting, false);
    atomic_store(&s->speech_ended, false);
    s->stopped_listening = s->reply_observed = false;
    const app_opus_format_t format = {snapshot->sample_rate, snapshot->frame_ms};
    if (app_audio_voice_set_downstream(s->audio, generation, format) != APP_AUDIO_OK)
        return failed(s, "decoder_format", ESP_ERR_INVALID_STATE);
    /* The pinned sender serializes AUTO as wire mode "auto". AUTO_STOP is a
     * distinct enum and would be serialized as "unknown" by this version. */
    atomic_store(&s->accepting, true);
    const esp_err_t error =
        esp_xiaozhi_chat_send_start_listening(chat, ESP_XIAOZHI_CHAT_LISTENING_MODE_AUTO);
    if (error != ESP_OK) { session_voice_silence(s); return failed(s, "listen_start", error); }
    s->requested = false; s->begun = true; s->changed_ms = now;
    snapshot->voice_generation = generation;
    snapshot->sent_packets = snapshot->played_samples = 0U;
    snapshot->voice_rx_high_water = snapshot->voice_tx_high_water = 0U;
    if (s->prompt) {
        s->prompt_packet_ms = now - APP_OPUS_TX_FRAME_MS;
        snapshot->voice_state = APP_XIAOZHI_VOICE_SENDING;
        ESP_LOGI("app_dialogue", "turn=%lu scene prompt begin", (unsigned long)generation);
    }
    ESP_LOGI("app_dialogue", "turn=%lu auto; uplink=16000/60 downlink=%lu/%lu",
        (unsigned long)generation, (unsigned long)snapshot->sample_rate, (unsigned long)snapshot->frame_ms);
    return ESP_OK;
}

static esp_err_t send_prompt(session_voice_t *s, esp_xiaozhi_chat_handle_t chat,
                             app_xiaozhi_snapshot_t *snapshot, uint32_t now)
{
    if ((uint32_t)(now - s->changed_ms) >= PROMPT_UPLOAD_TIMEOUT_MS)
        return failed(s, "scene_upload_deadline", ESP_ERR_TIMEOUT);
    if ((uint32_t)(now - s->prompt_packet_ms) < APP_OPUS_TX_FRAME_MS) return ESP_OK;
    s->prompt_packet_ms = now;
    if (s->prompt_offset < s->prompt->size) {
        const uint8_t *frame = s->prompt->data + s->prompt_offset;
        const size_t size = prompt_packet_size(frame);
        const esp_err_t error = esp_xiaozhi_chat_send_audio_data(chat, (const char *)frame + 2, size);
        if (error != ESP_OK) return failed(s, "scene_audio_send", error);
        s->prompt_offset += size + 2U;
        ++snapshot->sent_packets;
        return ESP_OK;
    }
    const esp_err_t error = esp_xiaozhi_chat_send_stop_listening(chat);
    if (error != ESP_OK) return failed(s, "scene_listen_stop", error);
    s->stopped_listening = true;
    s->changed_ms = now;
    snapshot->voice_state = APP_XIAOZHI_VOICE_THINKING;
    ESP_LOGI("app_dialogue", "turn=%lu scene prompt sent; packets=%lu",
             (unsigned long)snapshot->voice_generation, (unsigned long)snapshot->sent_packets);
    return ESP_OK;
}

esp_err_t session_voice_step(session_voice_t *s, esp_xiaozhi_chat_handle_t chat,
                             app_xiaozhi_snapshot_t *snapshot, uint32_t now)
{
    if (!session_voice_active(snapshot)) return ESP_OK;
    if (s->requested) {
        if (s->resuming && (uint32_t)(now - s->changed_ms) < RELISTEN_SETTLE_MS) return ESP_OK;
        if (!atomic_load(&s->primed_generation)) {
            if (session_voice_prime(s, now) != APP_AUDIO_OK) return failed(s, "local_prime", ESP_ERR_INVALID_STATE);
            s->requested_ms = now;
            snapshot->voice_generation = atomic_load(&s->primed_generation);
        }
        if ((uint32_t)(now - s->requested_ms) >= PREPARE_TIMEOUT_MS) return failed(s, "prepare_deadline", ESP_ERR_TIMEOUT);
        if (app_audio_voice_read(s->audio, &s->audio_snapshot) != APP_AUDIO_OK) return failed(s, "prepare_snapshot", ESP_FAIL);
        if (s->audio_snapshot.state == APP_AUDIO_VOICE_ERROR) return failed(s, "prepare_audio", ESP_FAIL);
        if (!s->audio_snapshot.pending && s->audio_snapshot.state == APP_AUDIO_VOICE_LISTENING)
            snapshot->voice_state = APP_XIAOZHI_VOICE_LISTENING;
        if (s->prompt && (s->audio_snapshot.pending || s->audio_snapshot.state != APP_AUDIO_VOICE_WAITING))
            return ESP_OK;
        if (chat && snapshot->state == APP_XIAOZHI_CHECKED) return begin(s, chat, snapshot, now);
        return ESP_OK;
    }
    if (!s->begun || !chat) return failed(s, "wire_lease", ESP_ERR_INVALID_STATE);
    const esp_err_t callback_error = atomic_exchange(&s->callback_error, 0);
    if (callback_error != ESP_OK) return failed(s, "reply_callback", callback_error);
    if (app_audio_voice_read(s->audio, &s->audio_snapshot) != APP_AUDIO_OK) return failed(s, "audio_snapshot", ESP_FAIL);
    if (s->audio_snapshot.generation != snapshot->voice_generation) return failed(s, "audio_generation", ESP_ERR_INVALID_STATE);
    if (s->prompt && s->stopped_listening && !atomic_load(&s->reply_started) &&
        (uint32_t)(now - s->changed_ms) >= PROMPT_REPLY_TIMEOUT_MS)
        return failed(s, "scene_reply_deadline", ESP_ERR_TIMEOUT);
    if (s->audio_snapshot.pending) return ESP_OK;
    if (s->audio_snapshot.state == APP_AUDIO_VOICE_ERROR) return failed(s, "active_audio", ESP_FAIL);
    if (s->audio_snapshot.state == APP_AUDIO_VOICE_CANCELLED) return failed(s, "audio_cancelled", ESP_ERR_INVALID_STATE);
    if (s->audio_snapshot.state == APP_AUDIO_VOICE_LISTENING && snapshot->voice_state == APP_XIAOZHI_VOICE_PREPARING) {
        snapshot->voice_state = APP_XIAOZHI_VOICE_LISTENING;
        ESP_LOGI("app_dialogue", "turn=%lu listening; prepare_ms=%lu local_ms=%lu", (unsigned long)snapshot->voice_generation,
                 (unsigned long)(uint32_t)(now - s->requested_ms),
                 (unsigned long)(uint32_t)(s->audio_snapshot.capture_started_ms - s->requested_ms));
    }
    const bool server_endpoint = atomic_load(&s->speech_ended);
    if (server_endpoint && !s->stopped_listening) {
        s->stopped_listening = true; s->changed_ms = now;
        snapshot->voice_state = APP_XIAOZHI_VOICE_THINKING;
        ESP_LOGI("app_dialogue", "turn=%lu auto endpoint; sent=%lu", (unsigned long)snapshot->voice_generation,
                 (unsigned long)snapshot->sent_packets);
    }
    if (s->prompt && !s->stopped_listening) {
        if (!atomic_load(&s->accepting)) return ESP_OK;
        return send_prompt(s, chat, snapshot, now);
    }
    for (unsigned i = 0; !s->prompt && i < UPLINK_BATCH &&
         s->audio_snapshot.state != APP_AUDIO_VOICE_COMPLETE; ++i) {
        const app_audio_result_t taken = app_audio_voice_take(s->audio, snapshot->voice_generation, &s->packet);
        if (taken == APP_AUDIO_EMPTY) break;
        if (taken != APP_AUDIO_OK) return failed(s, "uplink_mailbox", ESP_FAIL);
        /* Retire any in-flight capture tail after server endpointing. It belongs
         * to the completed utterance and must not enter the next listen window. */
        if (atomic_load(&s->speech_ended)) continue;
        const esp_err_t error = esp_xiaozhi_chat_send_audio_data(chat, (const char *)s->packet.data, s->packet.size);
        if (error != ESP_OK) return failed(s, "uplink_send", error);
        ++snapshot->sent_packets;
    }
    if (!s->stopped_listening && s->audio_snapshot.tx_finished) {
        (void)app_audio_voice_read(s->audio, &s->audio_snapshot);
        if (!s->audio_snapshot.tx_queued && !atomic_load(&s->speech_ended)) {
            const esp_err_t error = esp_xiaozhi_chat_send_stop_listening(chat);
            if (error != ESP_OK) return failed(s, "listen_stop", error);
            s->stopped_listening = true; s->changed_ms = now;
            snapshot->voice_state = APP_XIAOZHI_VOICE_THINKING;
            ESP_LOGI("app_dialogue", "turn=%lu limit/manual stop; sent=%lu samples=%lu",
                (unsigned long)snapshot->voice_generation, (unsigned long)snapshot->sent_packets,
                (unsigned long)s->audio_snapshot.captured_samples);
        }
    }
    if (atomic_load(&s->reply_started)) {
        if (!s->reply_observed) {
            s->reply_observed = true;
            s->changed_ms = s->last_progress_ms = now; s->last_played_samples = 0U;
        }
        if (s->audio_snapshot.played_samples != s->last_played_samples) {
            s->last_progress_ms = now; s->last_played_samples = s->audio_snapshot.played_samples;
        }
        if (s->audio_snapshot.state == APP_AUDIO_VOICE_PLAYING)
            snapshot->voice_state = APP_XIAOZHI_VOICE_SPEAKING;
        if (s->audio_snapshot.state == APP_AUDIO_VOICE_DRAINING)
            snapshot->voice_state = APP_XIAOZHI_VOICE_DRAINING;
        if (s->audio_snapshot.state == APP_AUDIO_VOICE_COMPLETE && atomic_load(&s->reply_ended)) {
            ++snapshot->completed_turns;
            const bool one_shot = (s->prompt && s->prompt->one_shot) ||
                s->handoff_generation == snapshot->voice_generation;
            s->prompt = NULL;
            atomic_store(&s->prompt_active, false);
            atomic_store(&s->primed_generation, 0U);
            s->begun = false; s->requested = s->resuming = !one_shot;
            s->changed_ms = s->requested_ms = now;
            snapshot->voice_state = one_shot ? APP_XIAOZHI_VOICE_COMPLETE : APP_XIAOZHI_VOICE_PREPARING;
            ESP_LOGI("app_dialogue", "turn=%lu complete; played=%lu rx_peak=%u tx_peak=%u total=%lu",
                (unsigned long)snapshot->voice_generation, (unsigned long)s->audio_snapshot.played_samples,
                (unsigned)s->audio_snapshot.rx_high_water, (unsigned)s->audio_snapshot.tx_high_water,
                (unsigned long)snapshot->completed_turns);
        } else if ((uint32_t)(now - s->last_progress_ms) >= PLAYBACK_STALL_MS ||
                   (uint32_t)(now - s->changed_ms) >= MAX_REPLY_MS) return failed(s, "playback_deadline", ESP_ERR_TIMEOUT);
    } else if (s->stopped_listening && (uint32_t)(now - s->changed_ms) >= REPLY_TIMEOUT_MS)
        return failed(s, "reply_deadline", ESP_ERR_TIMEOUT);
    snapshot->played_samples = s->audio_snapshot.played_samples;
    snapshot->voice_rx_high_water = s->audio_snapshot.rx_high_water;
    snapshot->voice_tx_high_water = s->audio_snapshot.tx_high_water;
    return ESP_OK;
}
