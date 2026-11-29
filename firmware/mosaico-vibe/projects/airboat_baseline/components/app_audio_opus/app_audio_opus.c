// SPDX-License-Identifier: Apache-2.0
#include "app_audio_opus.h"
#include <stdlib.h>
#include <string.h>
#include "opus.h"

#define BIT_RATE 24000
#define MAX_FRAME_MS 60U

typedef struct {
    app_opus_packet_t packets[APP_OPUS_QUEUE_PACKETS];
    size_t head;
    size_t count;
} packet_ring_t;

struct app_opus {
    OpusEncoder *encoder;
    OpusDecoder *decoder;
    packet_ring_t tx;
    packet_ring_t rx;
    int16_t input[APP_OPUS_TX_SAMPLES];
    int16_t output[APP_OPUS_MAX_FRAME_SAMPLES];
    size_t input_count;
    size_t output_count;
    size_t output_position;
    size_t rx_frame_samples;
    uint32_t tx_sequence;
    uint32_t rx_sequence;
    app_opus_format_t downstream;
    app_opus_snapshot_t snapshot;
};

static bool valid_format(app_opus_format_t f)
{
    const bool rate = f.sample_rate == 8000U || f.sample_rate == 12000U || f.sample_rate == 16000U ||
                      f.sample_rate == 24000U || f.sample_rate == 48000U;
    return rate && (f.frame_ms == 10U || f.frame_ms == 20U || f.frame_ms == 40U || f.frame_ms == MAX_FRAME_MS);
}

static app_opus_result_t admit(struct app_opus *s, uint32_t generation)
{
    if (s == NULL) return APP_OPUS_ARGUMENT;
    if (generation != s->snapshot.generation) return APP_OPUS_STALE;
    return s->snapshot.active ? APP_OPUS_OK : APP_OPUS_STATE;
}

static app_opus_packet_t *ring_tail(packet_ring_t *ring)
{
    return &ring->packets[(ring->head + ring->count) % APP_OPUS_QUEUE_PACKETS];
}

static void ring_remove(packet_ring_t *ring)
{
    memset(&ring->packets[ring->head], 0, sizeof(ring->packets[ring->head]));
    ring->head = (ring->head + 1U) % APP_OPUS_QUEUE_PACKETS;
    --ring->count;
}

app_opus_result_t app_opus_create(app_opus_handle_t *out)
{
    if (out == NULL || *out != NULL) return APP_OPUS_ARGUMENT;
    struct app_opus *s = calloc(1U, sizeof(*s));
    if (s == NULL) return APP_OPUS_MEMORY;
    s->encoder = calloc(1U, (size_t)opus_encoder_get_size(1));
    s->decoder = calloc(1U, (size_t)opus_decoder_get_size(1));
    if (s->encoder == NULL || s->decoder == NULL) {
        free(s->encoder); free(s->decoder); free(s);
        return APP_OPUS_MEMORY;
    }
    *out = s;
    return APP_OPUS_OK;
}

app_opus_result_t app_opus_destroy(app_opus_handle_t *handle)
{
    if (handle == NULL) return APP_OPUS_ARGUMENT;
    if (*handle == NULL) return APP_OPUS_OK;
    struct app_opus *s = *handle;
    memset(s->input, 0, sizeof(s->input));
    memset(s->output, 0, sizeof(s->output));
    free(s->encoder); free(s->decoder); free(s);
    *handle = NULL;
    return APP_OPUS_OK;
}

app_opus_result_t app_opus_begin(app_opus_handle_t s, uint32_t generation, app_opus_format_t downstream)
{
    if (s == NULL || !valid_format(downstream)) return APP_OPUS_ARGUMENT;
    memset(&s->tx, 0, sizeof(s->tx));
    memset(&s->rx, 0, sizeof(s->rx));
    memset(s->input, 0, sizeof(s->input));
    memset(s->output, 0, sizeof(s->output));
    memset(&s->snapshot, 0, sizeof(s->snapshot));
    s->input_count = s->output_count = s->output_position = 0U;
    s->tx_sequence = s->rx_sequence = 0U;
    s->downstream = downstream;
    s->rx_frame_samples = downstream.sample_rate * downstream.frame_ms / 1000U;
    s->snapshot.generation = generation;
    if (opus_encoder_init(s->encoder, APP_OPUS_TX_RATE, 1, OPUS_APPLICATION_VOIP) != OPUS_OK ||
        opus_decoder_init(s->decoder, (opus_int32)downstream.sample_rate, 1) != OPUS_OK ||
        opus_encoder_ctl(s->encoder, OPUS_SET_BITRATE(BIT_RATE)) != OPUS_OK ||
        opus_encoder_ctl(s->encoder, OPUS_SET_COMPLEXITY(0)) != OPUS_OK ||
        opus_encoder_ctl(s->encoder, OPUS_SET_DTX(1)) != OPUS_OK) return APP_OPUS_CODEC_ERROR;
    opus_int32 delay = 0;
    if (opus_encoder_ctl(s->encoder, OPUS_GET_LOOKAHEAD(&delay)) != OPUS_OK ||
        delay < 0 || delay >= (int)APP_OPUS_TX_SAMPLES) return APP_OPUS_CODEC_ERROR;
    s->snapshot.encoder_delay_samples = (uint16_t)delay;
    s->snapshot.active = true;
    return APP_OPUS_OK;
}

app_opus_result_t app_opus_set_downstream(app_opus_handle_t s, uint32_t generation,
                                        app_opus_format_t downstream)
{
    if (!valid_format(downstream)) return APP_OPUS_ARGUMENT;
    const app_opus_result_t state = admit(s, generation);
    if (state != APP_OPUS_OK) return state;
    if (s->rx_sequence || s->snapshot.rx_finished || s->snapshot.decoded_packets) return APP_OPUS_STATE;
    if (opus_decoder_init(s->decoder, (opus_int32)downstream.sample_rate, 1) != OPUS_OK)
        return APP_OPUS_CODEC_ERROR;
    s->downstream = downstream;
    s->rx_frame_samples = downstream.sample_rate * downstream.frame_ms / 1000U;
    return APP_OPUS_OK;
}

static app_opus_result_t encode(struct app_opus *s)
{
    app_opus_packet_t *packet = ring_tail(&s->tx);
    const int size = opus_encode(s->encoder, s->input, APP_OPUS_TX_SAMPLES,
                                 packet->data, APP_OPUS_PACKET_BYTES);
    if (size <= 0) { s->snapshot.active = false; return APP_OPUS_CODEC_ERROR; }
    packet->size = (uint16_t)size;
    packet->generation = s->snapshot.generation;
    packet->sequence = s->tx_sequence++;
    ++s->tx.count;
    ++s->snapshot.encoded_packets;
    s->snapshot.encoded_bytes += (uint32_t)size;
    if (s->tx.count > s->snapshot.tx_high_water) s->snapshot.tx_high_water = (uint32_t)s->tx.count;
    s->input_count = 0U;
    return APP_OPUS_OK;
}

app_opus_result_t app_opus_push_pcm(app_opus_handle_t s, uint32_t generation, const int16_t *pcm, size_t count)
{
    if (pcm == NULL || count == 0U || count > APP_OPUS_TX_SAMPLES) return APP_OPUS_ARGUMENT;
    const app_opus_result_t state = admit(s, generation);
    if (state != APP_OPUS_OK) return state;
    if (s->snapshot.tx_finished) return APP_OPUS_STATE;
    const size_t total = s->input_count + count;
    if (total >= APP_OPUS_TX_SAMPLES && s->tx.count == APP_OPUS_QUEUE_PACKETS) return APP_OPUS_FULL;
    const size_t space = APP_OPUS_TX_SAMPLES - s->input_count;
    const size_t take = count < space ? count : space;
    memcpy(s->input + s->input_count, pcm, take * sizeof(*pcm));
    s->input_count += take;
    s->snapshot.source_samples += (uint32_t)count;
    if (s->input_count == APP_OPUS_TX_SAMPLES) {
        const app_opus_result_t result = encode(s);
        if (result != APP_OPUS_OK) return result;
    }
    if (take < count) {
        memcpy(s->input, pcm + take, (count - take) * sizeof(*pcm));
        s->input_count = count - take;
    }
    return APP_OPUS_OK;
}

app_opus_result_t app_opus_finish_tx(app_opus_handle_t s, uint32_t generation)
{
    const app_opus_result_t state = admit(s, generation);
    if (state != APP_OPUS_OK) return state;
    if (s->snapshot.tx_finished) return APP_OPUS_OK;
    const size_t required = s->input_count != 0U ? 2U : 1U;
    if (APP_OPUS_QUEUE_PACKETS - s->tx.count < required) return APP_OPUS_FULL;
    if (s->input_count != 0U) {
        memset(s->input + s->input_count, 0, (APP_OPUS_TX_SAMPLES - s->input_count) * sizeof(*s->input));
        const app_opus_result_t result = encode(s);
        if (result != APP_OPUS_OK) return result;
    }
    /* Flush the algorithmic delay even when the source ends exactly on a frame. */
    memset(s->input, 0, sizeof(s->input));
    const app_opus_result_t result = encode(s);
    if (result == APP_OPUS_OK) s->snapshot.tx_finished = true;
    return result;
}

app_opus_result_t app_opus_take_packet(app_opus_handle_t s, uint32_t generation, app_opus_packet_t *out)
{
    if (out == NULL) return APP_OPUS_ARGUMENT;
    const app_opus_result_t state = admit(s, generation);
    if (state != APP_OPUS_OK) return state;
    if (s->tx.count == 0U) return APP_OPUS_EMPTY;
    *out = s->tx.packets[s->tx.head];
    ring_remove(&s->tx);
    return APP_OPUS_OK;
}

app_opus_result_t app_opus_push_packet(app_opus_handle_t s, uint32_t generation, const uint8_t *data, size_t size)
{
    if (data == NULL || size == 0U || size > APP_OPUS_PACKET_BYTES) return APP_OPUS_ARGUMENT;
    const app_opus_result_t state = admit(s, generation);
    if (state != APP_OPUS_OK) return state;
    if (s->snapshot.rx_finished) return APP_OPUS_STATE;
    const int samples = opus_packet_get_nb_samples(data, (opus_int32)size, (opus_int32)s->downstream.sample_rate);
    if (samples != (int)s->rx_frame_samples || opus_packet_get_nb_channels(data) != 1) {
        ++s->snapshot.rejected_packets;
        return APP_OPUS_INVALID_PACKET;
    }
    if (s->rx.count == APP_OPUS_QUEUE_PACKETS) return APP_OPUS_FULL;
    app_opus_packet_t *packet = ring_tail(&s->rx);
    packet->generation = generation;
    packet->sequence = s->rx_sequence++;
    packet->size = (uint16_t)size;
    memcpy(packet->data, data, size);
    ++s->rx.count;
    if (s->rx.count > s->snapshot.rx_high_water) s->snapshot.rx_high_water = (uint32_t)s->rx.count;
    return APP_OPUS_OK;
}

app_opus_result_t app_opus_finish_rx(app_opus_handle_t s, uint32_t generation)
{
    const app_opus_result_t state = admit(s, generation);
    if (state == APP_OPUS_OK) s->snapshot.rx_finished = true;
    return state;
}

app_opus_result_t app_opus_pull_pcm(app_opus_handle_t s, uint32_t generation, int16_t *pcm, size_t capacity, size_t *written)
{
    if (written == NULL) return APP_OPUS_ARGUMENT;
    *written = 0U;
    if (pcm == NULL || capacity == 0U || capacity > APP_OPUS_MAX_FRAME_SAMPLES) return APP_OPUS_ARGUMENT;
    const app_opus_result_t state = admit(s, generation);
    if (state != APP_OPUS_OK) return state;
    if (s->output_position == s->output_count) {
        if (s->rx.count == 0U) return APP_OPUS_EMPTY;
        const app_opus_packet_t *packet = &s->rx.packets[s->rx.head];
        const int count = opus_decode(s->decoder, packet->data, packet->size, s->output,
                                      (int)s->rx_frame_samples, 0);
        ring_remove(&s->rx);
        if (count != (int)s->rx_frame_samples) { s->snapshot.active = false; return APP_OPUS_CODEC_ERROR; }
        s->output_count = (size_t)count;
        s->output_position = 0U;
        ++s->snapshot.decoded_packets;
    }
    const size_t remaining = s->output_count - s->output_position;
    const size_t count = remaining < capacity ? remaining : capacity;
    memcpy(pcm, s->output + s->output_position, count * sizeof(*pcm));
    s->output_position += count;
    s->snapshot.decoded_samples += (uint32_t)count;
    *written = count;
    return APP_OPUS_OK;
}

app_opus_result_t app_opus_cancel(app_opus_handle_t s, uint32_t generation)
{
    if (s == NULL) return APP_OPUS_ARGUMENT;
    if (generation != s->snapshot.generation) return APP_OPUS_STALE;
    memset(&s->tx, 0, sizeof(s->tx));
    memset(&s->rx, 0, sizeof(s->rx));
    memset(s->input, 0, sizeof(s->input));
    memset(s->output, 0, sizeof(s->output));
    s->input_count = s->output_count = s->output_position = 0U;
    s->snapshot.active = false;
    return APP_OPUS_OK;
}

app_opus_result_t app_opus_read(app_opus_handle_t s, app_opus_snapshot_t *out)
{
    if (s == NULL || out == NULL) return APP_OPUS_ARGUMENT;
    *out = s->snapshot;
    out->tx_queued = (uint16_t)s->tx.count;
    out->rx_queued = (uint16_t)s->rx.count;
    out->rx_drained = s->snapshot.rx_finished && s->rx.count == 0U && s->output_position == s->output_count;
    return APP_OPUS_OK;
}
