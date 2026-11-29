// SPDX-License-Identifier: Apache-2.0
#include "app_audio_service.h"
#include <string.h>

static bool valid_format(app_opus_format_t f)
{
    const bool rate = f.sample_rate == 8000U || f.sample_rate == 12000U || f.sample_rate == 16000U ||
                      f.sample_rate == 24000U || f.sample_rate == 48000U;
    return rate && (f.frame_ms == 10U || f.frame_ms == 20U || f.frame_ms == 40U || f.frame_ms == 60U);
}

static app_audio_result_t start(app_audio_handle_t s, uint32_t generation, app_opus_format_t format,
                                bool local, bool receive_first)
{
    if (!s || !generation || !valid_format(format)) return APP_AUDIO_INVALID_ARGUMENT;
    app_audio_os_lock(s->os);
    app_audio_result_t error = APP_AUDIO_OK;
    if (s->closing) error = APP_AUDIO_INVALID_STATE;
    else if (s->voice_reserved || s->has_pending || s->has_priority || s->in_flight ||
             s->published.state != APP_AUDIO_IDLE) error = APP_AUDIO_BUSY;
    else {
        s->wake_window = s->wake_event = false;
        if (++s->wake_generation == 0U) ++s->wake_generation;
        s->voice_generation = generation; s->voice_format = format;
        s->voice_reserved = s->voice_start = true;
        s->voice_format_pending = false;
        s->voice_local_wait = local;
        s->voice_receive_first = receive_first;
        s->voice_requested_ms = app_audio_os_now();
        s->rx_last_ms = 0U;
        s->voice_cancel = s->voice_finish = s->voice_reply = s->voice_end = false;
        s->tx_head = s->tx_count = s->rx_head = s->rx_count = 0U;
        memset(&s->voice_published, 0, sizeof(s->voice_published));
        s->voice_published.generation = generation;
        s->voice_published.pending = true;
    }
    app_audio_os_unlock(s->os);
    return error;
}

app_audio_result_t app_audio_voice_start(app_audio_handle_t s, uint32_t generation, app_opus_format_t format)
{
    return start(s, generation, format, false, false);
}

app_audio_result_t app_audio_voice_prepare(app_audio_handle_t s, uint32_t generation)
{
    return start(s, generation, (app_opus_format_t){24000U, 60U}, true, false);
}

app_audio_result_t app_audio_voice_prepare_reply(app_audio_handle_t s, uint32_t generation)
{
    return start(s, generation, (app_opus_format_t){24000U, 60U}, true, true);
}

static app_audio_result_t admit(struct app_audio *s, uint32_t generation)
{
    if (s->voice_generation != generation) return APP_AUDIO_STALE;
    if (!s->voice_reserved || s->closing || s->voice_cancel) return APP_AUDIO_INVALID_STATE;
    return APP_AUDIO_OK;
}

app_audio_result_t app_audio_voice_set_downstream(app_audio_handle_t s, uint32_t generation,
                                                app_opus_format_t format)
{
    if (!s || !valid_format(format)) return APP_AUDIO_INVALID_ARGUMENT;
    app_audio_os_lock(s->os);
    app_audio_result_t result = admit(s, generation);
    if (result == APP_AUDIO_OK && (s->voice_reply || s->voice_end || s->rx_count ||
        s->voice_published.state >= APP_AUDIO_VOICE_PLAYING)) result = APP_AUDIO_INVALID_STATE;
    if (result == APP_AUDIO_OK) {
        s->voice_format = format; s->voice_format_pending = true; s->voice_local_wait = false;
    }
    app_audio_os_unlock(s->os);
    return result;
}

app_audio_result_t app_audio_voice_finish(app_audio_handle_t s, uint32_t generation)
{
    if (!s) return APP_AUDIO_INVALID_ARGUMENT;
    app_audio_os_lock(s->os);
    const app_audio_result_t error = admit(s, generation);
    if (error == APP_AUDIO_OK) s->voice_finish = true;
    app_audio_os_unlock(s->os);
    return error;
}

app_audio_result_t app_audio_voice_take(app_audio_handle_t s, uint32_t generation, app_opus_packet_t *packet)
{
    if (!s || !packet) return APP_AUDIO_INVALID_ARGUMENT;
    app_audio_os_lock(s->os);
    app_audio_result_t error = admit(s, generation);
    /* A network poll may overlap final playback completion. The completed
     * generation still owns its immutable packet mailbox until the next START. */
    if (error == APP_AUDIO_INVALID_STATE && !s->voice_reserved && !s->closing && !s->voice_cancel &&
        s->voice_published.state == APP_AUDIO_VOICE_COMPLETE) error = APP_AUDIO_OK;
    if (error == APP_AUDIO_OK) {
        if (!s->tx_count) error = APP_AUDIO_EMPTY;
        else {
            *packet = s->voice_tx[s->tx_head];
            s->tx_head = (s->tx_head + 1U) % APP_AUDIO_VOICE_TX_PACKETS;
            --s->tx_count;
        }
    }
    app_audio_os_unlock(s->os);
    return error;
}

app_audio_result_t app_audio_voice_reply(app_audio_handle_t s, uint32_t generation, bool end)
{
    if (!s) return APP_AUDIO_INVALID_ARGUMENT;
    app_audio_os_lock(s->os);
    app_audio_result_t error = admit(s, generation);
    if (error == APP_AUDIO_OK) {
        if (end) s->voice_end = true;
        else if (s->voice_end) error = APP_AUDIO_INVALID_STATE;
        else s->voice_reply = true;
    }
    app_audio_os_unlock(s->os);
    return error;
}

app_audio_result_t app_audio_voice_push(app_audio_handle_t s, uint32_t generation,
                                      const uint8_t *data, size_t size)
{
    if (!s || !data || !size || size > APP_OPUS_PACKET_BYTES) return APP_AUDIO_INVALID_ARGUMENT;
    app_audio_os_lock(s->os);
    app_audio_result_t error = admit(s, generation);
    if (error == APP_AUDIO_OK) {
        if (s->voice_end) error = APP_AUDIO_INVALID_STATE;
        else if (s->rx_count == APP_AUDIO_VOICE_RX_PACKETS) error = APP_AUDIO_FULL;
        else {
            app_opus_packet_t *packet = &s->voice_rx[(s->rx_head + s->rx_count) % APP_AUDIO_VOICE_RX_PACKETS];
            packet->generation = generation; packet->size = (uint16_t)size;
            memcpy(packet->data, data, size); ++s->rx_count;
            const uint32_t now = app_audio_os_now();
            if (s->voice_published.received_packets) {
                const uint32_t gap = now - s->rx_last_ms;
                if (gap > s->voice_published.rx_gap_max_ms) s->voice_published.rx_gap_max_ms = gap;
            }
            s->rx_last_ms = now;
            ++s->voice_published.received_packets;
            if (s->rx_count > s->voice_published.rx_high_water)
                s->voice_published.rx_high_water = (uint16_t)s->rx_count;
        }
    }
    app_audio_os_unlock(s->os);
    return error;
}

app_audio_result_t app_audio_voice_cancel(app_audio_handle_t s, uint32_t generation)
{
    if (!s) return APP_AUDIO_INVALID_ARGUMENT;
    app_audio_os_lock(s->os);
    const app_audio_result_t error = s->voice_generation == generation ? APP_AUDIO_OK : APP_AUDIO_STALE;
    if (error == APP_AUDIO_OK) {
        s->voice_cancel = s->voice_reserved;
        s->tx_count = s->rx_count = 0U;
    }
    app_audio_os_unlock(s->os);
    return error;
}

app_audio_result_t app_audio_voice_read(app_audio_handle_t s, app_audio_voice_snapshot_t *out)
{
    if (!s || !out) return APP_AUDIO_INVALID_ARGUMENT;
    app_audio_os_lock(s->os);
    *out = s->voice_published;
    out->tx_queued = (uint16_t)s->tx_count; out->rx_queued = (uint16_t)s->rx_count;
    out->pending = s->voice_start || s->voice_cancel;
    app_audio_os_unlock(s->os);
    return APP_AUDIO_OK;
}

bool app_audio_voice_service_step(struct app_audio *s, uint32_t now)
{
    s->voice.io_paced = false;
    app_audio_os_lock(s->os);
    const bool cancel = s->voice_cancel;
    const bool start = s->voice_start;
    const bool finish = s->voice_finish;
    const bool reply = s->voice_reply;
    const bool configure = s->voice_format_pending;
    const bool receive_first = s->voice_receive_first;
    /* A UI request may arrive after this loop's `now` was sampled. Sample in
     * the same critical section as its timestamp; unsigned subtraction of an
     * older loop tick would turn a new request into an immediate timeout. */
    const bool expired = s->voice_local_wait &&
        (uint32_t)(app_audio_os_now() - s->voice_requested_ms) >= APP_AUDIO_VOICE_LOCAL_WAIT_MS;
    const uint32_t generation = s->voice_generation;
    const app_opus_format_t format = s->voice_format;
    s->voice_start = s->voice_cancel = s->voice_finish = s->voice_reply = false;
    s->voice_format_pending = false;
    app_audio_os_unlock(s->os);
    if (cancel) {
        s->voice_reply_waiting = false;
        /* Admission can be cancelled before the worker has opened this turn. */
        if (start) s->voice.snapshot.generation = generation;
        (void)app_audio_voice_core_cancel(&s->voice);
    }
    else {
        if (start) {
            s->voice_reply_waiting = false;
            const app_audio_result_t error = receive_first
                ? app_audio_voice_core_receive(&s->voice, generation, format, now)
                : app_audio_voice_core_start(&s->voice, generation, format, now);
            if (error != APP_AUDIO_OK) app_audio_voice_core_error(&s->voice, error);
            else if (!receive_first) s->voice.snapshot.capture_started_ms = app_audio_os_now();
        }
        if (expired) app_audio_voice_core_error(&s->voice, APP_AUDIO_TIMEOUT);
        if (configure && app_audio_voice_core_set_downstream(&s->voice, format) != APP_AUDIO_OK)
            app_audio_voice_core_error(&s->voice, APP_AUDIO_INVALID_STATE);
        /* Auto endpointing can deliver TTS while RX is still active. Retain the
         * reply request and its bounded packets until RX closes and TX flushes. */
        if (reply) s->voice_reply_waiting = true;
        if (finish || reply) app_audio_voice_core_finish(&s->voice);
        if (s->voice_reply_waiting && s->voice.snapshot.state == APP_AUDIO_VOICE_WAITING) {
            s->voice_reply_waiting = false;
            if (app_audio_voice_core_reply(&s->voice, false, now) != APP_AUDIO_OK)
                app_audio_voice_core_error(&s->voice, APP_AUDIO_INVALID_STATE);
        }
        app_audio_os_lock(s->os);
        const bool receive = s->rx_count != 0U &&
            (s->voice.snapshot.state == APP_AUDIO_VOICE_WAITING || s->voice.snapshot.state == APP_AUDIO_VOICE_PLAYING);
        if (receive) s->receive_packet = s->voice_rx[s->rx_head];
        const bool ended = s->voice_end && s->rx_count == 0U;
        app_audio_os_unlock(s->os);
        if (receive) {
            const app_audio_result_t pushed = app_audio_voice_core_push(&s->voice, &s->receive_packet);
            if (pushed == APP_AUDIO_OK) {
                app_audio_os_lock(s->os);
                if (s->rx_count) { s->rx_head = (s->rx_head + 1U) % APP_AUDIO_VOICE_RX_PACKETS; --s->rx_count; }
                app_audio_os_unlock(s->os);
            } else if (pushed != APP_AUDIO_FULL) app_audio_voice_core_error(&s->voice, pushed);
        }
        if (ended && !s->voice.snapshot.input_finished && s->voice.snapshot.state == APP_AUDIO_VOICE_PLAYING)
            (void)app_audio_voice_core_reply(&s->voice, true, now);
        app_audio_voice_core_step(&s->voice, now);
    }
    /* Publish/copy only under the mailbox lock. Codec and I2S never run in it. */
    app_audio_os_lock(s->os);
    const bool tx_full = s->voice.packet_ready && s->tx_count == APP_AUDIO_VOICE_TX_PACKETS;
    if (s->voice.packet_ready && !tx_full && !s->voice_cancel) {
        s->voice_tx[(s->tx_head + s->tx_count) % APP_AUDIO_VOICE_TX_PACKETS] = s->voice.packet;
        ++s->tx_count; s->voice.packet_ready = false;
        if (s->tx_count > s->voice_published.tx_high_water) s->voice_published.tx_high_water = (uint16_t)s->tx_count;
    }
    app_audio_os_unlock(s->os);
    if (tx_full) app_audio_voice_core_error(&s->voice, APP_AUDIO_FULL);
    const uint32_t elapsed = app_audio_os_now() - now;
    if (elapsed > s->voice.snapshot.worker_step_max_ms) s->voice.snapshot.worker_step_max_ms = elapsed;
    if (s->voice_published.state != s->voice.snapshot.state)
        app_audio_os_report_voice(&s->voice.snapshot);
    app_audio_os_lock(s->os);
    s->voice.snapshot.rx_high_water = s->voice_published.rx_high_water;
    s->voice.snapshot.tx_high_water = s->voice_published.tx_high_water;
    s->voice.snapshot.received_packets = s->voice_published.received_packets;
    s->voice.snapshot.rx_gap_max_ms = s->voice_published.rx_gap_max_ms;
    s->voice_published = s->voice.snapshot;
    if (!app_audio_voice_core_active(&s->voice) && !s->voice.resource_open && !s->voice_cancel) {
        s->voice_reserved = false;
        s->voice_end = false;
    }
    app_audio_os_unlock(s->os);
    return s->voice.io_paced;
}
