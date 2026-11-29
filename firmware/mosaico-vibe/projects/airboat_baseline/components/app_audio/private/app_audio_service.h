// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "app_audio_platform.h"
#include "app_audio_voice_core.h"
#include "app_audio_wake_core.h"

struct app_audio {
    app_audio_engine_t engine;
    app_audio_os_t *os;
    void *platform;
    app_audio_snapshot_t published;
    app_audio_volume_t volume;
    app_audio_action_t pending, priority;
    app_audio_track_id_t pending_music;
    bool has_pending, has_priority, closing, cleanup_ok, in_flight;
    app_audio_wake_core_t wake;
    app_audio_wake_snapshot_t wake_published;
    uint32_t wake_generation;
    bool wake_window, wake_event;
    app_audio_voice_core_t voice;
    app_audio_voice_snapshot_t voice_published;
    app_opus_format_t voice_format;
    app_opus_packet_t voice_tx[APP_AUDIO_VOICE_TX_PACKETS];
    app_opus_packet_t voice_rx[APP_AUDIO_VOICE_RX_PACKETS];
    app_opus_packet_t receive_packet; /* Owner scratch; never on the task stack. */
    size_t tx_head, tx_count, rx_head, rx_count;
    uint32_t voice_generation;
    uint32_t rx_last_ms;
    bool voice_format_pending;
    bool voice_local_wait;
    bool voice_receive_first;
    uint32_t voice_requested_ms;
    bool voice_reserved, voice_start, voice_finish, voice_reply, voice_end, voice_cancel;
    bool voice_reply_waiting; /* Audio owner: open playback after capture tail. */
};

bool app_audio_voice_service_step(struct app_audio *s, uint32_t now);
bool app_audio_wake_service_step(struct app_audio *s, bool available);
void app_audio_os_report_wake(const app_audio_wake_snapshot_t *snapshot);
