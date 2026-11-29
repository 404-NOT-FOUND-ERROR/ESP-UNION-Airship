// SPDX-License-Identifier: Apache-2.0
#include "app_audio_opus.h"
#include "opus.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    int16_t input[APP_OPUS_TX_SAMPLES];
    int16_t decoded[APP_OPUS_MAX_FRAME_SAMPLES];
    int16_t reference[APP_OPUS_MAX_FRAME_SAMPLES];
    app_opus_packet_t packet;
    app_opus_snapshot_t snapshot;
} buffers_t;

static void start(app_opus_handle_t codec, uint32_t generation, uint32_t rate, uint32_t ms)
{
    const app_opus_format_t format = {rate, ms};
    assert(app_opus_begin(codec, generation, format) == APP_OPUS_OK);
}

static void drain(app_opus_handle_t codec, uint32_t generation, buffers_t *b, size_t samples)
{
    size_t position = 0U;
    while (position < samples) {
        size_t written = 999U;
        assert(app_opus_pull_pcm(codec, generation, b->decoded, 137U, &written) == APP_OPUS_OK);
        assert(written > 0U && written <= 137U);
        position += written;
    }
    assert(position == samples);
}

int main(void)
{
    unsigned checks = 0U;
    app_opus_handle_t codec = NULL;
    buffers_t *b = calloc(1U, sizeof(*b));
    assert(b);
    assert(app_opus_create(NULL) == APP_OPUS_ARGUMENT);
    assert(app_opus_destroy(NULL) == APP_OPUS_ARGUMENT);
    assert(app_opus_destroy(&codec) == APP_OPUS_OK);
    assert(app_opus_create(&codec) == APP_OPUS_OK);
    assert(app_opus_create(&codec) == APP_OPUS_ARGUMENT); ++checks;
    const app_opus_format_t bad_rate = {44100U, 60U}, bad_frame = {16000U, 120U};
    assert(app_opus_begin(codec, 1U, bad_rate) == APP_OPUS_ARGUMENT);
    assert(app_opus_begin(codec, 1U, bad_frame) == APP_OPUS_ARGUMENT); ++checks;
    const uint8_t silence[] = {0xf8U, 0xffU, 0xfeU};
    const uint32_t rates[] = {8000U, 12000U, 16000U, 24000U, 48000U};
    for (size_t rate = 0U; rate < sizeof(rates) / sizeof(rates[0]); ++rate) {
        start(codec, 10U + (uint32_t)rate, rates[rate], 20U);
        assert(app_opus_push_packet(codec, 10U + (uint32_t)rate, silence, sizeof(silence)) == APP_OPUS_OK);
        assert(app_opus_finish_rx(codec, 10U + (uint32_t)rate) == APP_OPUS_OK);
        drain(codec, 10U + (uint32_t)rate, b, rates[rate] / 50U);
        assert(app_opus_read(codec, &b->snapshot) == APP_OPUS_OK && b->snapshot.rx_drained);
    } ++checks;
    start(codec, 20U, 16000U, 60U);
    for (size_t i = 0U; i < APP_OPUS_TX_SAMPLES; ++i)
        b->input[i] = (int16_t)(12000.0 * sin(2.0 * 3.141592653589793 * 440.0 * (double)i / 16000.0));
    assert(app_opus_push_pcm(codec, 19U, b->input, 320U) == APP_OPUS_STALE);
    assert(app_opus_push_pcm(codec, 20U, b->input, 0U) == APP_OPUS_ARGUMENT);
    assert(app_opus_push_pcm(codec, 20U, b->input, 961U) == APP_OPUS_ARGUMENT); ++checks;
    for (unsigned i = 0U; i < 3U; ++i)
        assert(app_opus_push_pcm(codec, 20U, b->input + i * 320U, 320U) == APP_OPUS_OK);
    assert(app_opus_take_packet(codec, 20U, &b->packet) == APP_OPUS_OK);
    assert(b->packet.sequence == 0U && b->packet.generation == 20U && b->packet.size > 0U);
    assert(opus_packet_get_nb_samples(b->packet.data, b->packet.size, 16000) == 960);
    assert(opus_packet_get_nb_channels(b->packet.data) == 1); ++checks;
    assert(app_opus_push_packet(codec, 20U, b->packet.data, b->packet.size) == APP_OPUS_OK);
    int error = 0;
    OpusDecoder *reference = opus_decoder_create(16000, 1, &error);
    assert(reference && error == OPUS_OK);
    assert(opus_decode(reference, b->packet.data, b->packet.size, b->reference, 960, 0) == 960);
    size_t written = 0U;
    assert(app_opus_pull_pcm(codec, 20U, b->decoded, 960U, &written) == APP_OPUS_OK && written == 960U);
    assert(memcmp(b->decoded, b->reference, 960U * sizeof(int16_t)) == 0);
    opus_decoder_destroy(reference); ++checks;
    assert(app_opus_finish_tx(codec, 20U) == APP_OPUS_OK);
    assert(app_opus_take_packet(codec, 20U, &b->packet) == APP_OPUS_OK && b->packet.sequence == 1U);
    assert(app_opus_finish_tx(codec, 20U) == APP_OPUS_OK);
    assert(app_opus_take_packet(codec, 20U, &b->packet) == APP_OPUS_EMPTY);
    assert(app_opus_push_pcm(codec, 20U, b->input, 1U) == APP_OPUS_STATE); ++checks;
    start(codec, 21U, 16000U, 60U);
    assert(app_opus_push_pcm(codec, 21U, b->input, 959U) == APP_OPUS_OK);
    assert(app_opus_push_pcm(codec, 21U, b->input, 42U) == APP_OPUS_OK);
    assert(app_opus_finish_tx(codec, 21U) == APP_OPUS_OK);
    assert(app_opus_read(codec, &b->snapshot) == APP_OPUS_OK);
    assert(b->snapshot.source_samples == 1001U && b->snapshot.encoded_packets == 3U);
    assert(b->snapshot.encoder_delay_samples > 0U && b->snapshot.encoder_delay_samples < 960U); ++checks;
    start(codec, 22U, 16000U, 60U);
    for (unsigned i = 0U; i < APP_OPUS_QUEUE_PACKETS; ++i)
        assert(app_opus_push_pcm(codec, 22U, b->input, 960U) == APP_OPUS_OK);
    assert(app_opus_push_pcm(codec, 22U, b->input, 960U) == APP_OPUS_FULL);
    assert(app_opus_finish_tx(codec, 22U) == APP_OPUS_FULL);
    assert(app_opus_read(codec, &b->snapshot) == APP_OPUS_OK);
    assert(b->snapshot.source_samples == 8U * 960U && b->snapshot.tx_high_water == 8U); ++checks;
    for (unsigned i = 0U; i < APP_OPUS_QUEUE_PACKETS; ++i) {
        assert(app_opus_take_packet(codec, 22U, &b->packet) == APP_OPUS_OK);
        assert(b->packet.sequence == i);
        assert(app_opus_push_packet(codec, 22U, b->packet.data, b->packet.size) == APP_OPUS_OK);
    }
    assert(app_opus_push_packet(codec, 22U, b->packet.data, b->packet.size) == APP_OPUS_FULL);
    assert(app_opus_finish_rx(codec, 22U) == APP_OPUS_OK);
    assert(app_opus_read(codec, &b->snapshot) == APP_OPUS_OK && !b->snapshot.rx_drained);
    drain(codec, 22U, b, 8U * 960U);
    assert(app_opus_read(codec, &b->snapshot) == APP_OPUS_OK && b->snapshot.rx_drained);
    assert(b->snapshot.decoded_packets == 8U && b->snapshot.rx_high_water == 8U); ++checks;
    start(codec, 23U, 16000U, 60U);
    assert(app_opus_push_packet(codec, 23U, silence, sizeof(silence)) == APP_OPUS_INVALID_PACKET);
    const uint8_t malformed[] = {0x03U};
    assert(app_opus_push_packet(codec, 23U, malformed, sizeof(malformed)) == APP_OPUS_INVALID_PACKET);
    assert(app_opus_push_packet(codec, 23U, silence, APP_OPUS_PACKET_BYTES + 1U) == APP_OPUS_ARGUMENT);
    assert(app_opus_read(codec, &b->snapshot) == APP_OPUS_OK && b->snapshot.rejected_packets == 2U); ++checks;
    assert(app_opus_push_pcm(codec, 23U, b->input, 960U) == APP_OPUS_OK);
    assert(app_opus_cancel(codec, 22U) == APP_OPUS_STALE);
    assert(app_opus_cancel(codec, 23U) == APP_OPUS_OK);
    assert(app_opus_take_packet(codec, 23U, &b->packet) == APP_OPUS_STATE);
    start(codec, 24U, 24000U, 60U);
    assert(app_opus_push_packet(codec, 23U, b->packet.data, b->packet.size) == APP_OPUS_STALE);
    assert(app_opus_take_packet(codec, 24U, &b->packet) == APP_OPUS_EMPTY);
    assert(app_opus_read(codec, &b->snapshot) == APP_OPUS_OK && b->snapshot.encoded_packets == 0U); ++checks;
    for (size_t i = 0U; i < sizeof(rates) / sizeof(rates[0]); ++i) {
        start(codec, 30U + (uint32_t)i, rates[i], 60U);
        assert(app_opus_push_pcm(codec, 30U + (uint32_t)i, b->input, 960U) == APP_OPUS_OK);
        assert(app_opus_take_packet(codec, 30U + (uint32_t)i, &b->packet) == APP_OPUS_OK);
        assert(app_opus_push_packet(codec, 30U + (uint32_t)i, b->packet.data, b->packet.size) == APP_OPUS_OK);
        drain(codec, 30U + (uint32_t)i, b, rates[i] * 60U / 1000U);
    } ++checks;
    assert(app_opus_destroy(&codec) == APP_OPUS_OK && codec == NULL);
    free(b);
    printf("Opus codec: %u groups passed (real vectors, rates, exact frames, atomic queues, cancel, drain)\n", checks);
    return 0;
}
