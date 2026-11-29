// SPDX-License-Identifier: Apache-2.0
#include "app_audio_engine.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    bool open;
    bool playback;
    bool begin_fail;
    bool end_fail;
    bool transfer_fail;
    bool stall;
    bool oversize;
    size_t short_count;
    size_t position;
    size_t written;
    bool expect_chime;
    unsigned nonzero;
    unsigned opens;
    unsigned closes;
    app_audio_engine_t *engine;
} fake_t;
static int16_t sample(size_t position) { return (int16_t)((position % 30001U) - 15000); }
static app_audio_result_t begin(void *context, bool playback)
{
    fake_t *f = context;
    assert(!f->open);
    f->open = true;
    f->playback = playback;
    f->position = f->written = 0U;
    ++f->opens;
    return f->begin_fail ? APP_AUDIO_IO_ERROR : APP_AUDIO_OK;
}
static size_t actual(fake_t *f, size_t count)
{
    if (f->stall) return 0U;
    return f->short_count != 0U && f->short_count < count ? f->short_count : count;
}
static app_audio_result_t read_pcm(void *context, int16_t *pcm, size_t count, size_t *done)
{
    fake_t *f = context;
    assert(f->open && !f->playback);
    *done = actual(f, count);
    for (size_t i = 0; i < *done; ++i) pcm[i] = sample(f->position++);
    if (f->oversize) *done = count + 1U;
    return f->transfer_fail ? APP_AUDIO_IO_ERROR : f->short_count || f->stall ? APP_AUDIO_TIMEOUT : APP_AUDIO_OK;
}
static app_audio_result_t write_pcm(void *context, const int16_t *pcm, size_t count, size_t *done)
{
    fake_t *f = context;
    assert(f->open && f->playback);
    *done = actual(f, count);
    for (size_t i = 0; i < *done; ++i) {
        if (f->expect_chime && f->written < APP_AUDIO_SAMPLE_RATE * 320U / 1000U) {
            if (pcm[i]) ++f->nonzero;
        } else if (!f->expect_chime && f->written < f->engine->snapshot.sample_count) assert(pcm[i] == f->engine->pcm[f->written]);
        else assert(pcm[i] == 0);
        ++f->written;
    }
    return f->transfer_fail ? APP_AUDIO_IO_ERROR : f->short_count || f->stall ? APP_AUDIO_TIMEOUT : APP_AUDIO_OK;
}
static app_audio_result_t end(void *context)
{
    fake_t *f = context;
    ++f->closes;
    if (f->end_fail) return APP_AUDIO_IO_ERROR;
    f->open = false;
    return APP_AUDIO_OK;
}
static void reset(app_audio_engine_t *e, fake_t *f)
{
    memset(f, 0, sizeof(*f));
    f->engine = e;
    const app_audio_io_t io = {.begin=begin, .read=read_pcm, .write=write_pcm, .end=end, .simulated=true};
    app_audio_engine_init(e, &io, f);
}
static uint32_t run(app_audio_engine_t *e, uint32_t now)
{
    for (unsigned i=0U; app_audio_engine_active(e) && i<5000U; ++i, now+=20U) app_audio_engine_step(e, now);
    assert(!app_audio_engine_active(e));
    return now;
}
static uint32_t hash(const app_audio_engine_t *e)
{
    uint32_t value = 2166136261U;
    const uint8_t *bytes = (const uint8_t *)e->pcm;
    for (size_t i=0; i<sizeof(e->pcm); ++i) value = (value ^ bytes[i]) * 16777619U;
    return value;
}
int main(void)
{
    app_audio_engine_t *e = malloc(sizeof(*e));
    fake_t *f = calloc(1U, sizeof(*f));
    assert(e && f);
    unsigned checks = 0U;
    reset(e,f);
    assert(app_audio_engine_command(e,APP_AUDIO_PLAY,0U)==APP_AUDIO_INVALID_STATE); ++checks;
    assert(app_audio_engine_command(e,(app_audio_action_t)99,0U)==APP_AUDIO_INVALID_ARGUMENT); ++checks;
    assert(app_audio_engine_command(e,APP_AUDIO_RECORD,0U)==APP_AUDIO_OK);
    assert(app_audio_engine_command(e,APP_AUDIO_RECORD,0U)==APP_AUDIO_BUSY); ++checks;
    uint32_t now=run(e,0U);
    assert(e->snapshot.ready && e->snapshot.sample_count==48000U && e->snapshot.recorded_ms==3000U);
    for(size_t i=0;i<48000U;++i) assert(e->pcm[i]==sample(i));
    assert(f->opens==1U && !f->open && e->snapshot.completed_recordings==1U); ++checks;
    const uint32_t recorded_hash=hash(e);
    assert(app_audio_engine_command(e,APP_AUDIO_PLAY,now)==APP_AUDIO_OK);
    while(e->snapshot.state==APP_AUDIO_PLAYING) {app_audio_engine_step(e,now);now+=20U;}
    assert(e->snapshot.state==APP_AUDIO_DRAINING && e->snapshot.completed_playbacks==0U && f->open); ++checks;
    while(!e->tail_finished) {app_audio_engine_step(e,now);now+=20U;}
    assert(f->written==48000U+1280U);
    app_audio_engine_step(e,e->tail_finished_ms+59U);
    assert(e->snapshot.state==APP_AUDIO_DRAINING && f->open);
    app_audio_engine_step(e,e->tail_finished_ms+60U);
    assert(e->snapshot.completed_playbacks==1U && !f->open); ++checks;
    assert(hash(e)==recorded_hash); ++checks;
    f->expect_chime=true;
    assert(app_audio_engine_command(e,APP_AUDIO_CHIME,now)==APP_AUDIO_OK);
    now=run(e,now);
    assert(f->nonzero>0U && f->written==5120U+1280U && e->snapshot.completed_playbacks==2U);
    assert(e->snapshot.sample_count==48000U && hash(e)==recorded_hash); ++checks;
    f->expect_chime=false;
    assert(app_audio_engine_command(e,APP_AUDIO_CLEAR,now)==APP_AUDIO_OK);
    assert(!e->snapshot.ready && e->snapshot.sample_count==0U);
    for(size_t i=0;i<48000U;++i) assert(e->pcm[i]==0); ++checks;
    reset(e,f); f->short_count=137U;
    assert(app_audio_engine_command(e,APP_AUDIO_RECORD,0U)==APP_AUDIO_OK); now=run(e,0U);
    assert(e->snapshot.sample_count==48000U && e->snapshot.error==APP_AUDIO_OK);
    for(size_t i=0;i<48000U;++i) assert(e->pcm[i]==sample(i)); ++checks;
    assert(app_audio_engine_command(e,APP_AUDIO_PLAY,now)==APP_AUDIO_OK); run(e,now);
    assert(e->snapshot.completed_playbacks==1U && f->written==49280U); ++checks;
    reset(e,f); assert(app_audio_engine_command(e,APP_AUDIO_RECORD,0U)==APP_AUDIO_OK);
    for(unsigned i=0;i<5U;++i)app_audio_engine_step(e,i*20U);
    assert(app_audio_engine_command(e,APP_AUDIO_STOP,100U)==APP_AUDIO_OK);
    assert(e->snapshot.sample_count==1600U && e->snapshot.recorded_ms==100U && e->snapshot.ready && !f->open); ++checks;
    assert(app_audio_engine_command(e,APP_AUDIO_PLAY,120U)==APP_AUDIO_OK); app_audio_engine_step(e,120U);
    assert(app_audio_engine_command(e,APP_AUDIO_STOP,130U)==APP_AUDIO_OK);
    assert(e->snapshot.cancellations==2U && e->snapshot.completed_playbacks==0U && !f->open); ++checks;
    reset(e,f); f->begin_fail=true;
    assert(app_audio_engine_command(e,APP_AUDIO_RECORD,0U)==APP_AUDIO_IO_ERROR);
    assert(!f->open && f->closes==1U && e->snapshot.state==APP_AUDIO_ERROR); ++checks;
    reset(e,f); f->stall=true;
    assert(app_audio_engine_command(e,APP_AUDIO_RECORD,UINT32_MAX-100U)==APP_AUDIO_OK);
    run(e,UINT32_MAX-100U); assert(e->snapshot.error==APP_AUDIO_TIMEOUT && !e->snapshot.ready && !f->open); ++checks;
    reset(e,f); f->transfer_fail=true;
    assert(app_audio_engine_command(e,APP_AUDIO_RECORD,0U)==APP_AUDIO_OK);
    app_audio_engine_step(e,0U);assert(e->snapshot.error==APP_AUDIO_IO_ERROR && !e->snapshot.ready && !f->open); ++checks;
    reset(e,f); f->oversize=true;
    assert(app_audio_engine_command(e,APP_AUDIO_RECORD,0U)==APP_AUDIO_OK);
    app_audio_engine_step(e,0U);assert(e->snapshot.error==APP_AUDIO_IO_ERROR); ++checks;
    reset(e,f); assert(app_audio_engine_command(e,APP_AUDIO_RECORD,0U)==APP_AUDIO_OK);
    f->end_fail=true; assert(app_audio_engine_command(e,APP_AUDIO_STOP,10U)==APP_AUDIO_IO_ERROR);
    assert(e->resource_open && f->open && e->snapshot.state==APP_AUDIO_ERROR);
    assert(app_audio_engine_command(e,APP_AUDIO_RECORD,20U)==APP_AUDIO_BUSY);
    f->end_fail=false; assert(app_audio_engine_command(e,APP_AUDIO_CLEAR,30U)==APP_AUDIO_OK);
    assert(!f->open && !e->resource_open); ++checks;
    reset(e,f); app_audio_engine_command(e,APP_AUDIO_RECORD,0U); now=run(e,0U);
    app_audio_engine_command(e,APP_AUDIO_PLAY,now);
    while(e->snapshot.state==APP_AUDIO_PLAYING) {app_audio_engine_step(e,now);now+=20U;}
    app_audio_engine_step(e,now+500U); assert(e->snapshot.error==APP_AUDIO_TIMEOUT && !f->open); ++checks;
    reset(e,f); app_audio_engine_command(e,APP_AUDIO_RECORD,0U); now=run(e,0U);
    app_audio_engine_command(e,APP_AUDIO_PLAY,now);f->transfer_fail=true;
    app_audio_engine_step(e,now);assert(e->snapshot.error==APP_AUDIO_IO_ERROR && e->snapshot.ready && !f->open); ++checks;
    reset(e,f); app_audio_engine_command(e,APP_AUDIO_RECORD,0U);
    app_audio_engine_step(e,0U);app_audio_engine_step(e,10U);e->pcm[0]=INT16_MIN;
    app_audio_engine_command(e,APP_AUDIO_STOP,20U); assert(!f->open);
    app_audio_engine_command(e,APP_AUDIO_PLAY,40U);app_audio_engine_step(e,40U);
    assert(e->snapshot.peak_permille==1000U);
    app_audio_engine_command(e,APP_AUDIO_CLEAR,60U);assert(!f->open); ++checks;
    free(f);free(e);
    printf("audio engine: %u checks passed (exact PCM, drain, cancellation, cleanup, wraparound)\n",checks);
    return 0;
}
