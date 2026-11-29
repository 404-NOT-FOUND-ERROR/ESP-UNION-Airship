// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "app_audio_voice.h"
typedef struct {
    bool enabled;
    app_audio_voice_snapshot_t snapshot;
    unsigned begins, cancels, aborts;
} host_voice_fixture_t;
extern host_voice_fixture_t host_voice_fixture; /* Test-only boundary; no product globals. */
