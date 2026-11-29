// SPDX-License-Identifier: Apache-2.0
#include "app_audio_engine.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "local_track.inc"
static size_t written, nonzero, short_count, expected_samples;
static uint32_t opened_rate;
static bool open;
static unsigned alloc_calls,free_calls,fail_allocation;
static app_audio_result_t begin(void *c,bool playback)
{ (void)c;assert(playback && !open);open=true;return APP_AUDIO_OK; }
static app_audio_result_t begin_rate(void *c,bool playback,uint32_t rate)
{ opened_rate=rate;return begin(c,playback); }
static app_audio_result_t read_pcm(void *c,int16_t *p,size_t n,size_t *d)
{ (void)c;(void)p;(void)n;(void)d;assert(0);return APP_AUDIO_IO_ERROR; }
static app_audio_result_t write_pcm(void *c,const int16_t *p,size_t n,size_t *done)
{
    (void)c;assert(open);*done=short_count && short_count<n?short_count:n;
    for (size_t i=0;i<*done;++i) { if (p[i]) ++nonzero; if (written>=expected_samples) assert(!p[i]); ++written; }
    return *done<n?APP_AUDIO_TIMEOUT:APP_AUDIO_OK;
}
static app_audio_result_t end(void *c) { (void)c;open=false;return APP_AUDIO_OK; }
static void *buffer_alloc(void *c,size_t bytes)
{ (void)c;++alloc_calls;return alloc_calls==fail_allocation?NULL:malloc(bytes); }
static void buffer_free(void *c,void *buffer) { (void)c;++free_calls;free(buffer); }
int main(void)
{
    app_audio_engine_t *e=calloc(1,sizeof(*e));assert(e);
    const app_audio_io_t io={.begin=begin,.read=read_pcm,.write=write_pcm,.end=end,
        .begin_rate=begin_rate,.buffer_alloc=buffer_alloc,.buffer_free=buffer_free};
    app_audio_engine_init(e,&io,NULL);
    assert(app_opus_create(&e->roundtrip.codec)==APP_OPUS_OK);
    memset(e->pcm,37,sizeof(e->pcm));
    for (app_audio_track_id_t id=APP_AUDIO_TRACK_CLOUD;id<APP_AUDIO_TRACK_COUNT;++id) {
        const app_audio_track_t *track=app_audio_engine_track(id);assert(track && track->samples);
        expected_samples=track->samples;
        opened_rate=0U;
        written=nonzero=0;short_count=id==APP_AUDIO_TRACK_GENERAL?37:0;
        assert(app_audio_engine_music(e,id,0)==APP_AUDIO_OK);
        assert(opened_rate==track->sample_rate);
        assert(app_audio_engine_command(e,APP_AUDIO_RECORD,0)==APP_AUDIO_BUSY);
        uint32_t now=0;
        uint32_t decoded=0;
        while (app_audio_engine_active(e) && now<120000U) {
            app_audio_engine_step(e,now);now+=1;
            app_opus_snapshot_t step;assert(app_opus_read(e->roundtrip.codec,&step)==APP_OPUS_OK);
            assert(step.decoded_packets-decoded<=1U);decoded=step.decoded_packets;
        }
        assert(e->snapshot.state==APP_AUDIO_IDLE && !open && nonzero>100);
        assert(written==expected_samples+(size_t)track->sample_rate*80U/1000U);
        assert(e->snapshot.music_id==(uint8_t)id);
        assert(e->snapshot.music_duration_ms==expected_samples*1000U/track->sample_rate);
        assert(e->snapshot.music_sample_rate==track->sample_rate && !e->snapshot.music_underruns);
        assert(!e->music_pcm && !e->music_io);
        for (size_t i=0;i<sizeof(e->pcm)/sizeof(*e->pcm);++i) assert(e->pcm[i]==0x2525);
        app_opus_snapshot_t codec;assert(app_opus_read(e->roundtrip.codec,&codec)==APP_OPUS_OK && !codec.active);
    }
    expected_samples=app_audio_engine_track(APP_AUDIO_TRACK_COFFIN)->samples;
    written=nonzero=0;short_count=0;
    assert(app_audio_engine_music(e,APP_AUDIO_TRACK_COFFIN,0)==APP_AUDIO_OK);
    for (uint32_t now=0;now<5000 && written<=1600;now+=1) app_audio_engine_step(e,now);
    assert(app_audio_engine_command(e,APP_AUDIO_STOP,5001)==APP_AUDIO_OK);
    assert(e->snapshot.state==APP_AUDIO_IDLE && !open && e->snapshot.cancellations);
    assert(app_audio_engine_track(APP_AUDIO_TRACK_COUNT)==NULL);
    for (unsigned allocation=1;allocation<=2;++allocation) {
        const unsigned before_frees=free_calls;
        fail_allocation=alloc_calls+allocation;
        assert(app_audio_engine_music(e,APP_AUDIO_TRACK_GENERAL,6000)==APP_AUDIO_NO_MEMORY);
        assert(e->snapshot.state==APP_AUDIO_ERROR && e->snapshot.error==APP_AUDIO_NO_MEMORY);
        assert(!open && !e->music_pcm && !e->music_io);
        assert(free_calls-before_frees==allocation-1U);
        assert(app_audio_engine_command(e,APP_AUDIO_CLEAR,6001)==APP_AUDIO_OK);
    }
    fail_allocation=0U;
    /* Generic engine callers use the same allocation/failure path. */
    assert(app_audio_engine_command(e,APP_AUDIO_MUSIC,6010)==APP_AUDIO_OK);
    assert(e->music_pcm && e->music_io);
    assert(app_audio_engine_command(e,APP_AUDIO_STOP,6011)==APP_AUDIO_OK);
    assert(app_opus_destroy(&e->roundtrip.codec)==APP_OPUS_OK);free(e);
    puts("PASS installed songs: exact duration, PCM preserved, short writes, one decode per tick, allocation rollback and stop/release");
}
