// SPDX-License-Identifier: Apache-2.0
#include "app_audio_voice_core.h"
#include "opus.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

typedef struct {
    bool open, playback, stall, close_fail, begin_fail;
    uint32_t rate, written, samples, max_write;
    unsigned opens, closes;
} fake_t;
static app_audio_voice_core_t core;
static fake_t board;
static app_opus_packet_t packet;
static int16_t tts_pcm[2880];

static app_audio_result_t begin_rate(void *context, bool playback, uint32_t rate)
{
    fake_t *f=context; assert(!f->open); f->open=true; f->playback=playback;
    f->rate=rate; ++f->opens; return f->begin_fail ? APP_AUDIO_IO_ERROR : APP_AUDIO_OK;
}
static app_audio_result_t begin(void *context, bool playback) { return begin_rate(context,playback,16000U); }
static app_audio_result_t read_pcm(void *context, int16_t *pcm, size_t count, size_t *done)
{
    fake_t *f=context; assert(f->open && !f->playback && f->rate==16000U);
    *done=f->stall ? 0U : count;
    for(size_t i=0;i<*done;++i) pcm[i]=(int16_t)(((f->samples++%80U)*250U)-10000);
    return f->stall ? APP_AUDIO_TIMEOUT : APP_AUDIO_OK;
}
static app_audio_result_t write_pcm(void *context, const int16_t *pcm, size_t count, size_t *done)
{
    fake_t *f=context; assert(f->open && f->playback && pcm);
    *done=f->stall ? 0U : count;
    if(f->max_write && *done>f->max_write)*done=f->max_write;
    f->written+=(uint32_t)*done; return *done<count ? APP_AUDIO_TIMEOUT : APP_AUDIO_OK;
}
static app_audio_result_t end(void *context)
{
    fake_t *f=context; ++f->closes;
    if(f->close_fail)return APP_AUDIO_IO_ERROR;
    f->open=false; return APP_AUDIO_OK;
}
static void reset(void)
{
    if(core.codec)assert(app_opus_destroy(&core.codec)==APP_OPUS_OK);
    board=(fake_t){0};
    const app_audio_io_t io={.begin=begin,.begin_rate=begin_rate,.read=read_pcm,.write=write_pcm,.end=end};
    app_opus_handle_t codec=NULL; assert(app_opus_create(&codec)==APP_OPUS_OK);
    app_audio_voice_core_init(&core,&io,&board,codec);
}
static unsigned capture_and_finish(uint32_t generation,uint32_t rate,uint32_t *now)
{
    const app_opus_format_t format={rate,60};
    assert(app_audio_voice_core_start(&core,generation,format,*now)==APP_AUDIO_OK);
    unsigned packets=0;
    for(unsigned i=0;i<7U;++i) {
        app_audio_voice_core_step(&core,*now+=20U);
        assert(core.io_paced);
        if(core.packet_ready){++packets;core.packet_ready=false;}
    }
    assert(core.snapshot.captured_samples==2240U && board.rate==16000U);
    app_audio_voice_core_finish(&core);
    assert(!board.open);
    for(unsigned i=0;i<20U && !core.snapshot.tx_finished;++i) {
        app_audio_voice_core_step(&core,*now+=10U);
        if(core.packet_ready){++packets;core.packet_ready=false;}
    }
    assert(core.snapshot.tx_finished && core.snapshot.state==APP_AUDIO_VOICE_WAITING);
    app_audio_voice_core_step(&core,*now+=10U);
    assert(!core.io_paced); /* Cloud wait sleeps; no synthetic I/O keeps it busy. */
    assert(packets==4U); /* Two full, one partial, one lookahead flush. */
    return packets;
}
static void round(uint32_t rate,bool short_writes,uint32_t initial)
{
    reset(); uint32_t now=initial;
    capture_and_finish(3U,rate,&now);
    assert(app_audio_voice_core_reply(&core,false,now)==APP_AUDIO_OK && !board.open);
    board.max_write=short_writes ? 79U : 0U;
    int error=0; OpusEncoder *encoder=opus_encoder_create((opus_int32)rate,1,OPUS_APPLICATION_VOIP,&error);
    assert(encoder && error==OPUS_OK);
    const unsigned frame=rate*60U/1000U;
    for(unsigned i=0;i<frame;++i)tts_pcm[i]=(int16_t)((i%80U)*200U-8000U);
    unsigned sent=0; bool pending=false,ended=false;
    for(unsigned step=0;step<1500U && core.snapshot.state!=APP_AUDIO_VOICE_COMPLETE;++step) {
        if(sent<24U && !pending) {
            int size=opus_encode(encoder,tts_pcm,(int)frame,packet.data,APP_OPUS_PACKET_BYTES);
            assert(size>0); packet.size=(uint16_t)size; packet.generation=3U; pending=true;
        }
        if(pending) {
            app_audio_result_t result=app_audio_voice_core_push(&core,&packet);
            assert(result==APP_AUDIO_OK || result==APP_AUDIO_FULL);
            if(result==APP_AUDIO_OK){pending=false;++sent;}
        }
        if(sent==24U && !ended) {
            assert(app_audio_voice_core_reply(&core,true,now)==APP_AUDIO_OK); ended=true;
            assert(core.snapshot.state!=APP_AUDIO_VOICE_COMPLETE);
        }
        app_audio_voice_core_step(&core,now+=2U);
        assert(core.snapshot.state!=APP_AUDIO_VOICE_ERROR);
    }
    assert(core.snapshot.state==APP_AUDIO_VOICE_COMPLETE && !board.open);
    assert(core.snapshot.played_samples==24U*frame && core.snapshot.decoded_packets==24U);
    assert(board.written>=core.snapshot.played_samples+rate*80U/1000U);
    assert(board.opens==2U && board.closes==2U);
    opus_encoder_destroy(encoder);
}
static void late_first_packet(uint32_t initial,bool bounded)
{
    reset(); uint32_t now=initial;
    capture_and_finish(14U,24000U,&now);
    assert(app_audio_voice_core_reply(&core,false,now)==APP_AUDIO_OK);
    app_audio_voice_core_step(&core,now+=1200U);
    assert(!board.open);
    int error=0; OpusEncoder *encoder=opus_encoder_create(24000,1,OPUS_APPLICATION_VOIP,&error);
    assert(encoder && error==OPUS_OK);
    packet.generation=14U;
    packet.size=(uint16_t)opus_encode(encoder,tts_pcm,1440,packet.data,APP_OPUS_PACKET_BYTES);
    assert(packet.size>0U && app_audio_voice_core_push(&core,&packet)==APP_AUDIO_OK);
    app_audio_voice_core_step(&core,now+=10U);
    assert(!board.open); /* TTS generation time cannot consume the packet prefill budget. */
    if(bounded) {
        app_audio_voice_core_step(&core,now+=399U); assert(!board.open);
        app_audio_voice_core_step(&core,now+=1U); assert(board.open);
    } else {
        for(unsigned i=0;i<2U;++i) {
            assert(app_audio_voice_core_push(&core,&packet)==APP_AUDIO_OK);
            app_audio_voice_core_step(&core,now+=20U);
            assert(board.open==(i==1U));
        }
    }
    assert(app_audio_voice_core_cancel(&core)==APP_AUDIO_OK);
    opus_encoder_destroy(encoder);
}
int main(void)
{
    reset();
    assert(app_audio_voice_core_receive(&core,101U,(app_opus_format_t){24000U,60U},0U)==APP_AUDIO_OK);
    for(unsigned i=0;i<100U;++i)app_audio_voice_core_step(&core,i*20U);
    assert(!board.opens && !board.samples && !core.packet_ready && core.snapshot.tx_finished);
    assert(core.snapshot.state==APP_AUDIO_VOICE_WAITING && !core.snapshot.captured_samples);
    assert(app_audio_voice_core_set_downstream(&core,(app_opus_format_t){16000U,60U})==APP_AUDIO_OK);
    assert(app_audio_voice_core_cancel(&core)==APP_AUDIO_OK && !board.closes);
    late_first_packet(0U,false); late_first_packet(UINT32_MAX-1000U,false);
    late_first_packet(0U,true);
    round(16000U,false,0U); round(24000U,false,0U); round(24000U,true,0U);
    round(48000U,false,UINT32_MAX-200U);
    reset(); uint32_t now=0U; capture_and_finish(5U,24000U,&now);
    assert(app_audio_voice_core_reply(&core,false,now)==APP_AUDIO_OK);
    packet.generation=4U; packet.size=1U;packet.data[0]=0;
    assert(app_audio_voice_core_push(&core,&packet)==APP_AUDIO_STALE);
    assert(app_audio_voice_core_cancel(&core)==APP_AUDIO_OK && !board.open);
    app_audio_voice_core_step(&core,now+500U);
    assert(core.snapshot.state==APP_AUDIO_VOICE_CANCELLED && core.snapshot.played_samples==0U);
    const app_opus_format_t format={24000U,60U};
    assert(app_audio_voice_core_start(&core,6U,format,now)==APP_AUDIO_OK);
    assert(app_audio_voice_core_push(&core,&packet)==APP_AUDIO_STALE);
    board.stall=true;
    app_audio_voice_core_step(&core,now+260U);
    assert(core.snapshot.state==APP_AUDIO_VOICE_ERROR && core.snapshot.error==APP_AUDIO_TIMEOUT && !board.open);
    reset(); board.begin_fail=true;
    assert(app_audio_voice_core_start(&core,1U,format,0U)==APP_AUDIO_IO_ERROR && !board.open);
    reset(); assert(app_audio_voice_core_start(&core,1U,format,0U)==APP_AUDIO_OK);
    board.close_fail=true;
    assert(app_audio_voice_core_cancel(&core)==APP_AUDIO_IO_ERROR && core.resource_open);
    board.close_fail=false;
    assert(app_audio_voice_core_cancel(&core)==APP_AUDIO_OK && !core.resource_open);
    /* A decoder negotiation must retain the independently captured first words. */
    reset(); assert(app_audio_voice_core_start(&core,8U,format,0U)==APP_AUDIO_OK);
    for(unsigned i=0;i<3U;++i)app_audio_voice_core_step(&core,20U*(i+1U));
    assert(core.packet_ready && core.packet.sequence==0U);
    assert(app_audio_voice_core_set_downstream(&core,(app_opus_format_t){16000U,60U})==APP_AUDIO_OK);
    core.packet_ready=false;
    for(unsigned i=0;i<3U;++i)app_audio_voice_core_step(&core,80U+20U*i);
    assert(core.packet_ready && core.packet.sequence==1U && core.snapshot.captured_samples==1920U);
    assert(app_audio_voice_core_cancel(&core)==APP_AUDIO_OK);

    /* Delayed/bursty cloud audio: prefill before PA, one measured underrun,
     * then rebuffer without decoding a sparse packet into another tiny gap. */
    reset(); now=0U; capture_and_finish(9U,24000U,&now);
    assert(app_audio_voice_core_reply(&core,false,now)==APP_AUDIO_OK && !board.open);
    app_audio_voice_core_step(&core,now+=100U); assert(!board.open && !core.snapshot.silence_samples);
    int opus_error=0; OpusEncoder *encoder=opus_encoder_create(24000,1,OPUS_APPLICATION_VOIP,&opus_error);
    assert(encoder && opus_error==OPUS_OK);
    packet.generation=9U;
    packet.size=(uint16_t)opus_encode(encoder,tts_pcm,1440,packet.data,APP_OPUS_PACKET_BYTES);
    for(unsigned i=0;i<3U;++i) {
        assert(app_audio_voice_core_push(&core,&packet)==APP_AUDIO_OK);
        app_audio_voice_core_step(&core,now+=20U);
        assert(board.open==(i==2U));
    }
    while(!core.snapshot.underruns)app_audio_voice_core_step(&core,now+=14U);
    assert(core.snapshot.decoded_packets==3U && core.snapshot.underruns==1U);
    for(unsigned i=0;i<2U;++i) {
        assert(app_audio_voice_core_push(&core,&packet)==APP_AUDIO_OK);
        app_audio_voice_core_step(&core,now+=20U);
        assert(core.snapshot.decoded_packets==3U && core.snapshot.underruns==1U);
    }
    assert(app_audio_voice_core_push(&core,&packet)==APP_AUDIO_OK);
    assert(app_audio_voice_core_reply(&core,true,now)==APP_AUDIO_OK);
    for(unsigned i=0;i<150U && core.snapshot.state!=APP_AUDIO_VOICE_COMPLETE;++i)
        app_audio_voice_core_step(&core,now+=14U);
    assert(core.snapshot.state==APP_AUDIO_VOICE_COMPLETE && core.snapshot.played_samples==6U*1440U);
    assert(core.snapshot.underruns==1U && core.snapshot.silence_samples>0U && board.opens==2U);
    opus_encoder_destroy(encoder);
    assert(app_opus_destroy(&core.codec)==APP_OPUS_OK);
    puts("voice core: 13 groups passed; rates, exact speech, short writes, wrap, drain, cancel, stall, cleanup, negotiation retains TX, burst prefill/rebuffer, late first packet and bounded wait");
}
