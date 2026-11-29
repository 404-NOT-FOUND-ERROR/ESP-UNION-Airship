// SPDX-License-Identifier: Apache-2.0
#include "app_audio_roundtrip.h"
#include <string.h>

app_audio_result_t app_audio_roundtrip_begin(app_audio_roundtrip_t *s, uint32_t generation)
{
    if (s->codec == NULL) return APP_AUDIO_INVALID_STATE;
    const app_opus_format_t format = {APP_AUDIO_SAMPLE_RATE, APP_OPUS_TX_FRAME_MS};
    if (app_opus_begin(s->codec, generation, format) != APP_OPUS_OK) return APP_AUDIO_IO_ERROR;
    app_opus_snapshot_t snapshot;
    (void)app_opus_read(s->codec, &snapshot);
    s->skip = snapshot.encoder_delay_samples;
    s->count = s->position = s->source_position = 0U;
    s->generation = generation;
    s->finished = false;
    s->packet_pending = false;
    return APP_AUDIO_OK;
}

/* One bounded owner step moves at most one packet between the two rings. */
static app_audio_result_t pump(app_audio_roundtrip_t *s, const int16_t *source, size_t source_count)
{
    app_opus_snapshot_t snapshot;
    if (app_opus_read(s->codec, &snapshot) != APP_OPUS_OK) return APP_AUDIO_IO_ERROR;
    if (s->packet_pending) {
        const app_opus_result_t pushed = app_opus_push_packet(s->codec, s->generation, s->packet.data, s->packet.size);
        if (pushed == APP_OPUS_FULL) return APP_AUDIO_BUSY;
        if (pushed != APP_OPUS_OK) return APP_AUDIO_IO_ERROR;
        s->packet_pending = false;
        return APP_AUDIO_OK;
    }
    if (snapshot.tx_queued == 0U && !snapshot.tx_finished) {
        app_opus_result_t result;
        if (s->source_position < source_count) {
            const size_t remaining = source_count - s->source_position;
            const size_t count = remaining < APP_OPUS_TX_SAMPLES ? remaining : APP_OPUS_TX_SAMPLES;
            result = app_opus_push_pcm(s->codec, s->generation, source + s->source_position, count);
            if (result == APP_OPUS_OK) s->source_position += count;
        } else result = app_opus_finish_tx(s->codec, s->generation);
        if (result == APP_OPUS_FULL) return APP_AUDIO_BUSY;
        if (result != APP_OPUS_OK) return APP_AUDIO_IO_ERROR;
    }
    const app_opus_result_t taken = app_opus_take_packet(s->codec, s->generation, &s->packet);
    if (taken == APP_OPUS_OK) {
        s->packet_pending = true;
        return pump(s, source, source_count);
    }
    if (taken != APP_OPUS_EMPTY) return APP_AUDIO_IO_ERROR;
    (void)app_opus_read(s->codec, &snapshot);
    if (snapshot.tx_finished && !s->packet_pending && snapshot.tx_queued == 0U) {
        if (app_opus_finish_rx(s->codec, s->generation) != APP_OPUS_OK) return APP_AUDIO_IO_ERROR;
    }
    return APP_AUDIO_OK;
}

app_audio_result_t app_audio_roundtrip_next(app_audio_roundtrip_t *s, const int16_t *source,
                                         size_t source_count, size_t remaining)
{
    if (s->position < s->count) return APP_AUDIO_OK;
    s->count = s->position = 0U;
    /* Startup, one skipped lookahead fragment and one new frame fit in this bound. */
    for (unsigned attempt = 0U; attempt < 4U; ++attempt) {
        size_t done = 0U;
        const app_opus_result_t result = app_opus_pull_pcm(s->codec, s->generation, s->block,
                                                          APP_AUDIO_BLOCK_SAMPLES, &done);
        if (result == APP_OPUS_OK) {
            const size_t skip = s->skip < done ? s->skip : done;
            s->skip -= skip;
            done -= skip;
            if (done == 0U) continue;
            if (skip != 0U) memmove(s->block, s->block + skip, done * sizeof(*s->block));
            s->count = done < remaining ? done : remaining;
            return APP_AUDIO_OK;
        }
        if (result != APP_OPUS_EMPTY) return APP_AUDIO_IO_ERROR;
        const app_audio_result_t pumped = pump(s, source, source_count);
        if (pumped != APP_AUDIO_OK) return pumped;
    }
    return APP_AUDIO_BUSY;
}

app_audio_result_t app_audio_roundtrip_drain(app_audio_roundtrip_t *s, const int16_t *source, size_t source_count)
{
    /* Consume codec padding before the independent hardware/DMA drain. */
    size_t done = 0U;
    const app_opus_result_t pulled = app_opus_pull_pcm(s->codec, s->generation, s->block,
                                                      APP_AUDIO_BLOCK_SAMPLES, &done);
    if (pulled != APP_OPUS_OK && pulled != APP_OPUS_EMPTY) return APP_AUDIO_IO_ERROR;
    const app_audio_result_t pumped = pump(s, source, source_count);
    if (pumped != APP_AUDIO_OK) return pumped;
    app_opus_snapshot_t snapshot;
    (void)app_opus_read(s->codec, &snapshot);
    s->finished = snapshot.rx_drained;
    return APP_AUDIO_OK;
}

void app_audio_roundtrip_snapshot(app_audio_roundtrip_t *s, app_audio_snapshot_t *out)
{
    app_opus_snapshot_t snapshot;
    if (app_opus_read(s->codec, &snapshot) != APP_OPUS_OK) return;
    out->opus_packets = snapshot.encoded_packets;
    out->opus_bytes = snapshot.encoded_bytes;
    out->opus_decoded_packets = snapshot.decoded_packets;
    out->opus_tx_high_water = (uint16_t)snapshot.tx_high_water;
    out->opus_rx_high_water = (uint16_t)snapshot.rx_high_water;
    out->opus_delay_samples = snapshot.encoder_delay_samples;
    out->opus_drained = snapshot.rx_drained;
}

void app_audio_roundtrip_cancel(app_audio_roundtrip_t *s)
{
    if (s->codec != NULL) (void)app_opus_cancel(s->codec, s->generation);
    memset(&s->packet, 0, sizeof(s->packet));
    memset(s->block, 0, sizeof(s->block));
    s->count = s->position = 0U;
    s->packet_pending = false;
}
