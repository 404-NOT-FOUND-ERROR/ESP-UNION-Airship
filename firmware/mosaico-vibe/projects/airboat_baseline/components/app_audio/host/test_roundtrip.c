// SPDX-License-Identifier: Apache-2.0
#include "app_audio_engine.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    app_audio_engine_t engine;
    size_t written;
    size_t short_count;
    int16_t output[APP_AUDIO_CAPACITY_SAMPLES + 1280U];
    bool open;
} context_t;

static app_audio_result_t begin(void *c, bool playback)
{
    context_t *s = c; assert(playback && !s->open);
    s->open = true; s->written = 0U; return APP_AUDIO_OK;
}
static app_audio_result_t read_pcm(void *c, int16_t *p, size_t n, size_t *d)
{ (void)c; (void)p; (void)n; *d = 0U; return APP_AUDIO_IO_ERROR; }
static app_audio_result_t write_pcm(void *c, const int16_t *p, size_t n, size_t *d)
{
    context_t *s = c; assert(s->open);
    *d = s->short_count != 0U && n > s->short_count ? s->short_count : n;
    assert(s->written + *d <= APP_AUDIO_CAPACITY_SAMPLES + 1280U);
    memcpy(s->output + s->written, p, *d * sizeof(*p)); s->written += *d;
    return *d == n ? APP_AUDIO_OK : APP_AUDIO_TIMEOUT;
}
static app_audio_result_t end(void *c) { ((context_t *)c)->open = false; return APP_AUDIO_OK; }
static void prepare(context_t *s, size_t samples)
{
    memset(s, 0, sizeof(*s));
    const app_audio_io_t io = {.begin=begin, .read=read_pcm, .write=write_pcm, .end=end};
    app_audio_engine_init(&s->engine, &io, s);
    assert(app_opus_create(&s->engine.roundtrip.codec) == APP_OPUS_OK);
    for (size_t i = 0U; i < samples; ++i)
        s->engine.pcm[i] = (int16_t)(12000.0 * sin(2.0 * 3.141592653589793 * 440.0 * (double)i / 16000.0));
    s->engine.snapshot.ready = true;
    s->engine.snapshot.sample_count = (uint32_t)samples;
    s->engine.snapshot.recorded_ms = (uint32_t)(samples / 16U);
}
static uint32_t source_hash(context_t *s)
{
    uint32_t h = 2166136261U;
    for (size_t i = 0U; i < APP_AUDIO_CAPACITY_SAMPLES; ++i) h = (h ^ (uint16_t)s->engine.pcm[i]) * 16777619U;
    return h;
}
static void run(context_t *s)
{
    for (uint32_t now = 0U; app_audio_engine_active(&s->engine) && now < 20000U; now += 10U)
        app_audio_engine_step(&s->engine, now);
    assert(s->engine.snapshot.state == APP_AUDIO_IDLE && !s->open);
}
int main(void)
{
    unsigned checks = 0U;
    context_t *s = calloc(1U, sizeof(*s)); assert(s);
    prepare(s, 48000U);
    const uint32_t original = source_hash(s);
    assert(app_audio_engine_command(&s->engine, APP_AUDIO_PLAY_OPUS, 0U) == APP_AUDIO_OK);
    run(s);
    assert(s->written == 49280U && source_hash(s) == original);
    assert(s->engine.snapshot.opus_packets == 51U && s->engine.snapshot.opus_decoded_packets == 51U);
    assert(s->engine.snapshot.opus_drained && s->engine.snapshot.completed_playbacks == 1U); ++checks;
    double xy = 0.0, xx = 0.0, yy = 0.0;
    for (size_t i = 2000U; i < 46000U; ++i) {
        const double x = s->engine.pcm[i], y = s->output[i];
        xy += x*y; xx += x*x; yy += y*y;
    }
    const double correlation = xy / sqrt(xx*yy);
    printf("roundtrip correlation=%.6f bytes=%lu delay=%u\n", correlation,
           (unsigned long)s->engine.snapshot.opus_bytes, (unsigned)s->engine.snapshot.opus_delay_samples);
    assert(correlation > 0.85); ++checks;
    for (size_t i = 48000U; i < 49280U; ++i) assert(s->output[i] == 0); ++checks;
    assert(app_audio_engine_command(&s->engine, APP_AUDIO_PLAY_OPUS, 0U) == APP_AUDIO_OK);
    for (uint32_t now = 0U; now < 100U; now += 10U) app_audio_engine_step(&s->engine, now);
    assert(app_audio_engine_command(&s->engine, APP_AUDIO_STOP, 100U) == APP_AUDIO_OK);
    assert(!s->open && s->engine.snapshot.progress_ms == 0U && s->engine.snapshot.ready);
    app_opus_snapshot_t codec;
    assert(app_opus_read(s->engine.roundtrip.codec, &codec) == APP_OPUS_OK);
    assert(!codec.active && codec.rx_queued == 0U && codec.tx_queued == 0U); ++checks;
    assert(app_audio_engine_command(&s->engine, APP_AUDIO_PLAY_OPUS, 0U) == APP_AUDIO_OK);
    run(s); assert(source_hash(s) == original && s->engine.snapshot.completed_playbacks == 2U); ++checks;
    assert(app_opus_destroy(&s->engine.roundtrip.codec) == APP_OPUS_OK);
    prepare(s, 1001U); s->short_count = 37U;
    assert(app_audio_engine_command(&s->engine, APP_AUDIO_PLAY_OPUS, 0U) == APP_AUDIO_OK);
    run(s);
    assert(s->written == 1001U + 1280U && s->engine.snapshot.opus_packets == 3U && s->engine.snapshot.opus_drained); ++checks;
    assert(app_audio_engine_command(&s->engine, APP_AUDIO_CLEAR, 0U) == APP_AUDIO_OK);
    assert(!s->engine.snapshot.ready && s->engine.snapshot.sample_count == 0U); ++checks;
    assert(app_opus_destroy(&s->engine.roundtrip.codec) == APP_OPUS_OK);
    free(s);
    printf("Opus audio integration: %u groups passed (signal alignment, short writes, padding, stop, replay, drain)\n", checks);
    return 0;
}
