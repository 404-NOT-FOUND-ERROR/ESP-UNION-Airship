// SPDX-License-Identifier: Apache-2.0
#include "app_audio_voice_core.h"
#include <string.h>

#define NO_PROGRESS_MS 250U
#define TAIL_MS 80U
#define TAIL_SETTLE_MS 60U
#define DRAIN_TIMEOUT_MS 600U
#define PLAYBACK_PREFILL_MS 180U
#define PREFILL_LIMIT_MS 400U

bool app_audio_voice_core_active(const app_audio_voice_core_t *s)
{
    return s->snapshot.state >= APP_AUDIO_VOICE_LISTENING && s->snapshot.state <= APP_AUDIO_VOICE_DRAINING;
}

void app_audio_voice_core_init(app_audio_voice_core_t *s, const app_audio_io_t *io,
                              void *context, app_opus_handle_t codec)
{
    memset(s, 0, sizeof(*s));
    s->io = *io; s->context = context; s->codec = codec;
}

static app_audio_result_t close_io(app_audio_voice_core_t *s)
{
    if (!s->resource_open) return APP_AUDIO_OK;
    const app_audio_result_t error = s->io.end(s->context);
    if (error == APP_AUDIO_OK) s->resource_open = false;
    return error;
}

void app_audio_voice_core_error(app_audio_voice_core_t *s, app_audio_result_t error)
{
    const app_audio_result_t cleanup = close_io(s);
    (void)app_opus_cancel(s->codec, s->snapshot.generation);
    s->packet_ready = false;
    s->snapshot.state = APP_AUDIO_VOICE_ERROR;
    s->snapshot.error = cleanup == APP_AUDIO_OK ? error : cleanup;
    s->snapshot.peak_permille = 0U;
}

app_audio_result_t app_audio_voice_core_cancel(app_audio_voice_core_t *s)
{
    const app_audio_result_t error = close_io(s);
    (void)app_opus_cancel(s->codec, s->snapshot.generation);
    s->packet_ready = false;
    s->count = s->position = 0U;
    memset(s->block, 0, sizeof(s->block));
    s->snapshot.state = error == APP_AUDIO_OK ? APP_AUDIO_VOICE_CANCELLED : APP_AUDIO_VOICE_ERROR;
    s->snapshot.error = error;
    s->snapshot.peak_permille = 0U;
    return error;
}

static app_audio_result_t open_io(app_audio_voice_core_t *s, bool playback, uint32_t rate)
{
    s->resource_open = true; /* Also clean up a partial open. */
    if (s->io.begin_rate) return s->io.begin_rate(s->context, playback, rate);
    if (rate != APP_AUDIO_SAMPLE_RATE) return APP_AUDIO_INVALID_ARGUMENT;
    return s->io.begin(s->context, playback);
}

static app_audio_result_t start_turn(app_audio_voice_core_t *s, uint32_t generation,
                                     app_opus_format_t format, uint32_t now, bool receive_first)
{
    if (app_audio_voice_core_active(s) || s->resource_open) return APP_AUDIO_BUSY;
    if (app_opus_begin(s->codec, generation, format) != APP_OPUS_OK) return APP_AUDIO_INVALID_ARGUMENT;
    memset(&s->snapshot, 0, sizeof(s->snapshot));
    s->snapshot.generation = generation;
    s->snapshot.playback_rate = format.sample_rate;
    s->frame_ms = format.frame_ms;
    s->buffering = s->playback_started = s->prefill_clock_started = false;
    s->snapshot.state = receive_first ? APP_AUDIO_VOICE_WAITING : APP_AUDIO_VOICE_LISTENING;
    s->snapshot.tx_finished = receive_first;
    s->packet_ready = s->tail_finished = false;
    s->count = s->position = s->tail_written = 0U;
    const app_audio_result_t error = receive_first ? APP_AUDIO_OK : open_io(s, false, APP_AUDIO_SAMPLE_RATE);
    if (error != APP_AUDIO_OK) app_audio_voice_core_error(s, error);
    s->last_progress_ms = now;
    return error;
}

app_audio_result_t app_audio_voice_core_start(app_audio_voice_core_t *s, uint32_t generation,
                                            app_opus_format_t format, uint32_t now)
{
    return start_turn(s, generation, format, now, false);
}

app_audio_result_t app_audio_voice_core_receive(app_audio_voice_core_t *s, uint32_t generation,
                                              app_opus_format_t format, uint32_t now)
{
    return start_turn(s, generation, format, now, true);
}

app_audio_result_t app_audio_voice_core_set_downstream(app_audio_voice_core_t *s,
                                                      app_opus_format_t format)
{
    if (s->snapshot.state < APP_AUDIO_VOICE_LISTENING || s->snapshot.state > APP_AUDIO_VOICE_WAITING)
        return APP_AUDIO_INVALID_STATE;
    const app_opus_result_t result = app_opus_set_downstream(s->codec, s->snapshot.generation, format);
    if (result != APP_OPUS_OK) return APP_AUDIO_INVALID_ARGUMENT;
    s->snapshot.playback_rate = format.sample_rate;
    s->frame_ms = format.frame_ms;
    return APP_AUDIO_OK;
}

void app_audio_voice_core_finish(app_audio_voice_core_t *s)
{
    if (s->snapshot.state != APP_AUDIO_VOICE_LISTENING) return;
    const app_audio_result_t error = close_io(s);
    if (error != APP_AUDIO_OK) app_audio_voice_core_error(s, error);
    else s->snapshot.state = APP_AUDIO_VOICE_FINISHING;
}

app_audio_result_t app_audio_voice_core_reply(app_audio_voice_core_t *s, bool end, uint32_t now)
{
    if (end) {
        if (s->snapshot.state != APP_AUDIO_VOICE_PLAYING) return APP_AUDIO_INVALID_STATE;
        s->snapshot.input_finished = true;
        return app_opus_finish_rx(s->codec, s->snapshot.generation) == APP_OPUS_OK ? APP_AUDIO_OK : APP_AUDIO_IO_ERROR;
    }
    if (s->snapshot.state != APP_AUDIO_VOICE_WAITING) return APP_AUDIO_INVALID_STATE;
    s->snapshot.state = APP_AUDIO_VOICE_PLAYING;
    s->buffering = true;
    s->prefill_clock_started = false;
    s->reply_started_ms = now;
    s->count = s->position = 0U;
    s->last_progress_ms = now;
    return APP_AUDIO_OK;
}

app_audio_result_t app_audio_voice_core_push(app_audio_voice_core_t *s, const app_opus_packet_t *packet)
{
    if (s->snapshot.generation != packet->generation) return APP_AUDIO_STALE;
    if ((s->snapshot.state != APP_AUDIO_VOICE_WAITING && s->snapshot.state != APP_AUDIO_VOICE_PLAYING) ||
        s->snapshot.input_finished) return APP_AUDIO_INVALID_STATE;
    const app_opus_result_t result = app_opus_push_packet(s->codec, packet->generation, packet->data, packet->size);
    return result == APP_OPUS_OK ? APP_AUDIO_OK : result == APP_OPUS_FULL ? APP_AUDIO_FULL : APP_AUDIO_IO_ERROR;
}

static bool transfer(app_audio_voice_core_t *s, app_audio_result_t result, size_t done, size_t requested, uint32_t now)
{
    if (done > requested || (result != APP_AUDIO_OK && result != APP_AUDIO_TIMEOUT)) {
        app_audio_voice_core_error(s, APP_AUDIO_IO_ERROR); return false;
    }
    if (done) s->last_progress_ms = now;
    else if ((uint32_t)(now - s->last_progress_ms) >= NO_PROGRESS_MS) {
        app_audio_voice_core_error(s, APP_AUDIO_TIMEOUT); return false;
    }
    return true;
}

static void capture(app_audio_voice_core_t *s, uint32_t now)
{
    size_t done = 0U;
    s->io_paced = true;
    const app_audio_result_t result = s->io.read(s->context, s->block, APP_AUDIO_BLOCK_SAMPLES, &done);
    if (!transfer(s, result, done, APP_AUDIO_BLOCK_SAMPLES, now)) return;
    if (done && app_opus_push_pcm(s->codec, s->snapshot.generation, s->block, done) != APP_OPUS_OK) {
        app_audio_voice_core_error(s, APP_AUDIO_FULL); return;
    }
    uint32_t peak = 0U;
    for (size_t i = 0; i < done; ++i) {
        const int32_t value = s->block[i];
        const uint32_t magnitude = (uint32_t)(value < 0 ? -value : value);
        if (magnitude > peak) peak = magnitude;
    }
    s->snapshot.peak_permille = (uint16_t)(peak * 1000U / 32768U);
    s->snapshot.captured_samples += (uint32_t)done;
    if (s->snapshot.captured_samples >= APP_AUDIO_SAMPLE_RATE * APP_AUDIO_VOICE_MAX_LISTEN_MS / 1000U)
        app_audio_voice_core_finish(s);
}

static void play(app_audio_voice_core_t *s, uint32_t now)
{
    (void)app_opus_read(s->codec, &s->codec_snapshot);
    if (s->buffering) {
        if (s->codec_snapshot.rx_queued && !s->prefill_clock_started) {
            s->first_buffered_ms = now;
            s->prefill_clock_started = true;
        }
        const bool enough = s->codec_snapshot.rx_queued * s->frame_ms >= PLAYBACK_PREFILL_MS;
        const bool tail = s->snapshot.input_finished;
        /* Cloud generation time precedes the jitter buffer. Start its deadline
         * on the first actual packet, including after a network pause. */
        const bool bounded_wait = s->prefill_clock_started && s->codec_snapshot.rx_queued &&
            (uint32_t)(now - s->first_buffered_ms) >= PREFILL_LIMIT_MS;
        if (!enough && !tail && !bounded_wait) {
            if (!s->playback_started) return; /* Do not open/mute the PA on empty TTS. */
        } else {
            s->buffering = false;
            if (!s->playback_started) {
                if (s->codec_snapshot.rx_drained) {
                    s->snapshot.state = APP_AUDIO_VOICE_COMPLETE;
                    return;
                }
                /* Decode the first block before enabling the physical output. */
                const app_opus_result_t decoded = app_opus_pull_pcm(s->codec, s->snapshot.generation,
                    s->block, APP_AUDIO_BLOCK_SAMPLES, &s->count);
                if (decoded != APP_OPUS_OK || !s->count) {
                    app_audio_voice_core_error(s, APP_AUDIO_IO_ERROR); return;
                }
                s->position = 0U;
                const app_audio_result_t error = open_io(s, true, s->snapshot.playback_rate);
                if (error != APP_AUDIO_OK) { app_audio_voice_core_error(s, error); return; }
                s->playback_started = true;
                s->snapshot.playback_wait_ms = now - s->reply_started_ms;
                s->last_progress_ms = now;
            }
        }
    }
    if (s->buffering) {
        size_t done = 0U;
        s->io_paced = true;
        const app_audio_result_t error = s->io.write(s->context, s->silence, APP_AUDIO_BLOCK_SAMPLES, &done);
        if (transfer(s, error, done, APP_AUDIO_BLOCK_SAMPLES, now)) s->snapshot.silence_samples += (uint32_t)done;
        return;
    }
    if (s->position == s->count) {
        s->position = s->count = 0U;
        const app_opus_result_t result = app_opus_pull_pcm(s->codec, s->snapshot.generation,
            s->block, APP_AUDIO_BLOCK_SAMPLES, &s->count);
        if (result != APP_OPUS_OK && result != APP_OPUS_EMPTY) {
            app_audio_voice_core_error(s, APP_AUDIO_IO_ERROR); return;
        }
        (void)app_opus_read(s->codec, &s->codec_snapshot);
        s->snapshot.decoded_packets = s->codec_snapshot.decoded_packets;
        if (s->codec_snapshot.rx_drained && !s->count) {
            s->snapshot.state = APP_AUDIO_VOICE_DRAINING;
            s->drain_started_ms = now; return;
        }
        /* Network pauses are not I2S timeouts. No stale DMA word may repeat. */
        if (!s->count) {
            ++s->snapshot.underruns;
            s->buffering = true;
            s->prefill_clock_started = false;
            s->reply_started_ms = now;
            size_t done = 0U;
            s->io_paced = true;
            const app_audio_result_t error = s->io.write(s->context, s->silence, APP_AUDIO_BLOCK_SAMPLES, &done);
            if (transfer(s, error, done, APP_AUDIO_BLOCK_SAMPLES, now)) s->snapshot.silence_samples += (uint32_t)done;
            return;
        }
    }
    size_t done = 0U;
    const size_t requested = s->count - s->position;
    s->io_paced = true;
    const app_audio_result_t error = s->io.write(s->context, s->block + s->position, requested, &done);
    if (!transfer(s, error, done, requested, now)) return;
    s->position += done;
    s->snapshot.played_samples += (uint32_t)done;
}

static void drain(app_audio_voice_core_t *s, uint32_t now)
{
    if ((uint32_t)(now - s->drain_started_ms) >= DRAIN_TIMEOUT_MS) {
        app_audio_voice_core_error(s, APP_AUDIO_TIMEOUT); return;
    }
    const size_t tail = s->snapshot.playback_rate * TAIL_MS / 1000U;
    if (s->tail_written < tail) {
        size_t done = 0U;
        size_t count = tail - s->tail_written;
        if (count > APP_AUDIO_BLOCK_SAMPLES) count = APP_AUDIO_BLOCK_SAMPLES;
        s->io_paced = true;
        const app_audio_result_t error = s->io.write(s->context, s->silence, count, &done);
        if (transfer(s, error, done, count, now)) s->tail_written += done;
    } else if (!s->tail_finished) {
        s->tail_finished = true; s->tail_finished_ms = now;
    } else if ((uint32_t)(now - s->tail_finished_ms) >= TAIL_SETTLE_MS) {
        const app_audio_result_t error = close_io(s);
        if (error != APP_AUDIO_OK) app_audio_voice_core_error(s, error);
        else s->snapshot.state = APP_AUDIO_VOICE_COMPLETE;
    }
}

void app_audio_voice_core_step(app_audio_voice_core_t *s, uint32_t now)
{
    s->io_paced = false;
    if (s->snapshot.state == APP_AUDIO_VOICE_LISTENING) capture(s, now);
    if (s->snapshot.state == APP_AUDIO_VOICE_FINISHING) {
        const app_opus_result_t result = app_opus_finish_tx(s->codec, s->snapshot.generation);
        if (result != APP_OPUS_OK && result != APP_OPUS_FULL) app_audio_voice_core_error(s, APP_AUDIO_IO_ERROR);
    }
    if ((s->snapshot.state == APP_AUDIO_VOICE_LISTENING || s->snapshot.state == APP_AUDIO_VOICE_FINISHING) && !s->packet_ready) {
        const app_opus_result_t result = app_opus_take_packet(s->codec, s->snapshot.generation, &s->packet);
        if (result == APP_OPUS_OK) { s->packet_ready = true; ++s->snapshot.encoded_packets; }
        else if (result != APP_OPUS_EMPTY) app_audio_voice_core_error(s, APP_AUDIO_IO_ERROR);
        (void)app_opus_read(s->codec, &s->codec_snapshot);
        if (s->codec_snapshot.tx_finished && !s->codec_snapshot.tx_queued && !s->packet_ready) {
            s->snapshot.tx_finished = true; s->snapshot.state = APP_AUDIO_VOICE_WAITING;
        }
    }
    if (s->snapshot.state == APP_AUDIO_VOICE_PLAYING) play(s, now);
    else if (s->snapshot.state == APP_AUDIO_VOICE_DRAINING) drain(s, now);
}
