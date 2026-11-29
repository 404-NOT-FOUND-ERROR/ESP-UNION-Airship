// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define APP_OPUS_TX_RATE 16000U
#define APP_OPUS_TX_FRAME_MS 60U
#define APP_OPUS_TX_SAMPLES 960U
#define APP_OPUS_PACKET_BYTES 1275U
#define APP_OPUS_QUEUE_PACKETS 8U
#define APP_OPUS_MAX_FRAME_SAMPLES 2880U

typedef struct app_opus *app_opus_handle_t;
typedef enum {
    APP_OPUS_OK, APP_OPUS_ARGUMENT, APP_OPUS_MEMORY, APP_OPUS_STATE,
    APP_OPUS_FULL, APP_OPUS_EMPTY, APP_OPUS_STALE, APP_OPUS_INVALID_PACKET,
    APP_OPUS_CODEC_ERROR
} app_opus_result_t;

typedef struct {
    uint32_t sample_rate; /* Hz: 8000, 12000, 16000, 24000, 48000; mono only. */
    uint32_t frame_ms;    /* 10, 20, 40 or 60; must match the negotiated packet. */
} app_opus_format_t;

/* Application metadata is not part of the wire payload. Network adapters send
 * only data[0..size). A generation belongs to one local connection/utterance. */
typedef struct {
    uint32_t generation;
    uint32_t sequence;
    uint16_t size;
    uint8_t data[APP_OPUS_PACKET_BYTES];
} app_opus_packet_t;

typedef struct {
    uint32_t generation;
    uint32_t source_samples;
    uint32_t encoded_packets;
    uint32_t encoded_bytes;
    uint32_t decoded_packets;
    uint32_t decoded_samples;
    uint32_t rejected_packets;
    uint32_t tx_high_water;
    uint32_t rx_high_water;
    uint16_t tx_queued;
    uint16_t rx_queued;
    uint16_t encoder_delay_samples; /* At 16 kHz; local roundtrip trims this delay. */
    bool active;
    bool tx_finished;
    bool rx_finished;
    bool rx_drained; /* Decoded PCM consumed; hardware DMA is a separate boundary. */
} app_opus_snapshot_t;

/** One caller/owner serializes all operations. Creation preallocates codec states,
 * two bounded packet rings and PCM scratch; transfers allocate no heap memory. */
app_opus_result_t app_opus_create(app_opus_handle_t *out);
app_opus_result_t app_opus_destroy(app_opus_handle_t *handle);
/** Resets both directions. Validating a bad format leaves the current stream intact. */
app_opus_result_t app_opus_begin(app_opus_handle_t handle, uint32_t generation,
                               app_opus_format_t downstream);
/** Set the negotiated decoder format before the first RX packet. Keeps captured TX. */
app_opus_result_t app_opus_set_downstream(app_opus_handle_t handle, uint32_t generation,
                                        app_opus_format_t downstream);
/** Accept 1..960 PCM samples atomically, or FULL without consuming any samples. */
app_opus_result_t app_opus_push_pcm(app_opus_handle_t handle, uint32_t generation,
                                  const int16_t *pcm, size_t count);
/** Pad the final partial frame and append one 60ms silence frame for codec delay.
 * FULL is retryable and leaves the stream intact; a successful finish is idempotent. */
app_opus_result_t app_opus_finish_tx(app_opus_handle_t handle, uint32_t generation);
app_opus_result_t app_opus_take_packet(app_opus_handle_t handle, uint32_t generation,
                                     app_opus_packet_t *out);
/** Copies one Opus payload. FULL never drops or overwrites queued speech. */
app_opus_result_t app_opus_push_packet(app_opus_handle_t handle, uint32_t generation,
                                     const uint8_t *data, size_t size);
app_opus_result_t app_opus_finish_rx(app_opus_handle_t handle, uint32_t generation);
/** At most one frame decoded per call. EMPTY means wait for more packets or drained. */
app_opus_result_t app_opus_pull_pcm(app_opus_handle_t handle, uint32_t generation,
                                  int16_t *pcm, size_t capacity, size_t *written);
/** Discards queues and scratch. Old-generation submissions are then stale. */
app_opus_result_t app_opus_cancel(app_opus_handle_t handle, uint32_t generation);
app_opus_result_t app_opus_read(app_opus_handle_t handle, app_opus_snapshot_t *out);

#ifdef __cplusplus
}
#endif
