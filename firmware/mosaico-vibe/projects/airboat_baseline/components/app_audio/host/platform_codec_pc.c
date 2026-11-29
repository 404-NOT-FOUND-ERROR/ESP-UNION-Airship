// SPDX-License-Identifier: Apache-2.0
#include "app_audio_platform.h"
#include <stdlib.h>
#include <windows.h>

typedef struct {
    uint32_t phase, sample_rate;
    uint64_t origin_ms, transferred_samples;
    bool open, playback;
    uint8_t volume;
} pc_audio_t;

static void pace(pc_audio_t *pc, size_t count)
{
    pc->transferred_samples += count;
    const uint64_t due = pc->origin_ms + pc->transferred_samples * 1000U / pc->sample_rate;
    uint64_t now = GetTickCount64();
    while (now < due) {
        Sleep((DWORD)(due - now));
        now = GetTickCount64();
    }
}
static app_audio_result_t begin(void *context, bool playback)
{
    pc_audio_t *pc = context;
    if (pc->open) return APP_AUDIO_INVALID_STATE;
    pc->open = true;
    pc->playback = playback;
    pc->phase = 0U;
    pc->sample_rate = APP_AUDIO_SAMPLE_RATE;
    pc->origin_ms = GetTickCount64();
    pc->transferred_samples = 0U;
    return APP_AUDIO_OK;
}
static app_audio_result_t read_pcm(void *context, int16_t *pcm, size_t count, size_t *done)
{
    pc_audio_t *pc = context;
    if (!pc->open || pc->playback) return APP_AUDIO_INVALID_STATE;
    pace(pc, count);
    for (size_t i = 0U; i < count; ++i) {
        /* Synthetic triangular PCM; no Windows microphone or speaker is opened. */
        const int32_t phase = (int32_t)(pc->phase++ % 80U);
        pcm[i] = (int16_t)((phase < 40 ? phase : 80 - phase) * 500 - 10000);
    }
    *done = count;
    return APP_AUDIO_OK;
}
static app_audio_result_t write_pcm(void *context, const int16_t *pcm, size_t count, size_t *done)
{
    pc_audio_t *pc = context;
    (void)pcm;
    if (!pc->open || !pc->playback) return APP_AUDIO_INVALID_STATE;
    pace(pc, count);
    *done = count;
    return APP_AUDIO_OK;
}
static app_audio_result_t end(void *context) { ((pc_audio_t *)context)->open = false; return APP_AUDIO_OK; }
static app_audio_result_t begin_rate(void *context, bool playback, uint32_t sample_rate)
{
    const app_audio_result_t result = begin(context, playback);
    ((pc_audio_t *)context)->sample_rate = sample_rate;
    return result;
}
void *app_audio_platform_create(app_audio_io_t *io)
{
    *io = (app_audio_io_t){.begin=begin, .read=read_pcm, .write=write_pcm, .end=end,
                         .simulated=true, .begin_rate=begin_rate};
    return calloc(1U, sizeof(pc_audio_t));
}
void app_audio_platform_destroy(void *context) { free(context); }
app_audio_result_t app_audio_platform_set_volume(void *context, uint8_t percent)
{
    if (!context || percent > 100U) return APP_AUDIO_INVALID_ARGUMENT;
    ((pc_audio_t *)context)->volume = percent;
    return APP_AUDIO_OK;
}
