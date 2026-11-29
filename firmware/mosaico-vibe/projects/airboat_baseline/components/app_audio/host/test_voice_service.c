// SPDX-License-Identifier: Apache-2.0
#include "app_audio_voice.h"
#include "opus.h"
#include <assert.h>
#include <stdio.h>
#include <windows.h>

static app_audio_voice_snapshot_t snapshot;
static app_opus_packet_t packet;
static int16_t pcm[1440];
static void wait_state(app_audio_handle_t audio,app_audio_voice_state_t wanted)
{
    for(unsigned i=0;i<500U;++i) {
        assert(app_audio_voice_read(audio,&snapshot)==APP_AUDIO_OK);
        assert(snapshot.state!=APP_AUDIO_VOICE_ERROR);
        if(snapshot.state==wanted && !snapshot.pending)return;
        Sleep(5U);
    }
    assert(0 && "voice owner did not reach expected state");
}
int main(void)
{
    app_audio_handle_t audio=NULL; assert(app_audio_create(&audio)==APP_AUDIO_OK);
    const app_opus_format_t format={24000U,60U};
    int error=0; OpusEncoder *encoder=opus_encoder_create(24000,1,OPUS_APPLICATION_VOIP,&error);
    assert(encoder && error==OPUS_OK);
    for(unsigned i=0;i<1440U;++i)pcm[i]=(int16_t)((i%80U)*200U-8000U);
    packet.size=(uint16_t)opus_encode(encoder,pcm,1440,packet.data,APP_OPUS_PACKET_BYTES);
    assert(packet.size>0U);
    for(uint32_t turn=1;turn<=3U;++turn) {
        assert(app_audio_voice_start(audio,turn,format)==APP_AUDIO_OK);
        assert(app_audio_post(audio,APP_AUDIO_RECORD)==APP_AUDIO_BUSY);
        wait_state(audio,APP_AUDIO_VOICE_LISTENING); Sleep(300U);
        assert(app_audio_voice_read(audio,&snapshot)==APP_AUDIO_OK);
        assert(snapshot.captured_samples>=3840U);
        if(turn==2U) {
            /* Server AUTO can reply before local RX closes or TX flushes. */
            assert(app_audio_voice_reply(audio,turn,false)==APP_AUDIO_OK);
            for(unsigned i=0;i<8U;++i)assert(app_audio_voice_push(audio,turn,packet.data,packet.size)==APP_AUDIO_OK);
            assert(app_audio_voice_reply(audio,turn,true)==APP_AUDIO_OK);
        } else assert(app_audio_voice_finish(audio,turn)==APP_AUDIO_OK);
        unsigned taken=0;
        for(unsigned i=0;i<300U;++i) {
            app_opus_packet_t uplink;
            app_audio_result_t result;
            while((result=app_audio_voice_take(audio,turn,&uplink))==APP_AUDIO_OK){assert(uplink.generation==turn);++taken;}
            assert(result==APP_AUDIO_EMPTY);
            assert(app_audio_voice_read(audio,&snapshot)==APP_AUDIO_OK);
            if(snapshot.tx_finished && !snapshot.tx_queued)break;
            Sleep(5U);
        }
        assert(taken>=2U);
        if(turn!=2U) {
            assert(snapshot.state==APP_AUDIO_VOICE_WAITING);
            assert(app_audio_voice_reply(audio,turn,false)==APP_AUDIO_OK);
            for(unsigned i=0;i<8U;++i)assert(app_audio_voice_push(audio,turn,packet.data,packet.size)==APP_AUDIO_OK);
            assert(app_audio_voice_reply(audio,turn,true)==APP_AUDIO_OK);
        }
        wait_state(audio,APP_AUDIO_VOICE_COMPLETE);
        assert(snapshot.played_samples==8U*1440U && snapshot.decoded_packets==8U);
        assert(app_audio_voice_take(audio,turn,&packet)==APP_AUDIO_EMPTY);
        assert(app_audio_voice_push(audio,turn-1U,packet.data,packet.size)==APP_AUDIO_STALE);
    }
    assert(app_audio_voice_start(audio,4U,format)==APP_AUDIO_OK);
    assert(app_audio_voice_cancel(audio,4U)==APP_AUDIO_OK);
    wait_state(audio,APP_AUDIO_VOICE_CANCELLED);
    assert(snapshot.generation==4U);
    Sleep(30U);
    assert(app_audio_post(audio,APP_AUDIO_RECORD)==APP_AUDIO_OK);
    Sleep(60U); assert(app_audio_post(audio,APP_AUDIO_STOP)==APP_AUDIO_OK);Sleep(60U);
    assert(app_audio_voice_start(audio,5U,format)==APP_AUDIO_OK);
    wait_state(audio,APP_AUDIO_VOICE_LISTENING);
    bool full=false;
    for(unsigned i=0;i<1000U;++i) {
        app_audio_result_t result=app_audio_voice_push(audio,5U,packet.data,packet.size);
        if(result==APP_AUDIO_FULL){full=true;break;}
        assert(result==APP_AUDIO_OK);
    }
    assert(full);
    assert(app_audio_voice_cancel(audio,5U)==APP_AUDIO_OK);
    wait_state(audio,APP_AUDIO_VOICE_CANCELLED);
    Sleep(30U);
    const uint32_t requested=(uint32_t)GetTickCount64();
    assert(app_audio_voice_prepare(audio,6U)==APP_AUDIO_OK);
    wait_state(audio,APP_AUDIO_VOICE_LISTENING);
    assert((uint32_t)(snapshot.capture_started_ms-requested)<100U);
    Sleep(1400U); /* Keep all first words during a simulated TLS/hello delay. */
    assert(app_audio_voice_read(audio,&snapshot)==APP_AUDIO_OK && snapshot.tx_queued>=20U);
    assert(app_audio_voice_set_downstream(audio,6U,(app_opus_format_t){16000U,60U})==APP_AUDIO_OK);
    unsigned sequence=0U;
    while(app_audio_voice_take(audio,6U,&packet)==APP_AUDIO_OK)assert(packet.sequence==sequence++);
    assert(sequence>=20U);
    assert(app_audio_voice_cancel(audio,6U)==APP_AUDIO_OK);
    wait_state(audio,APP_AUDIO_VOICE_CANCELLED);Sleep(30U);
    assert(app_audio_voice_prepare(audio,7U)==APP_AUDIO_OK);
    Sleep(APP_AUDIO_VOICE_LOCAL_WAIT_MS+150U);
    assert(app_audio_voice_read(audio,&snapshot)==APP_AUDIO_OK);
    assert(snapshot.state==APP_AUDIO_VOICE_ERROR && snapshot.error==APP_AUDIO_TIMEOUT && !snapshot.pending);
    Sleep(30U);
    assert(app_audio_voice_prepare_reply(audio,8U)==APP_AUDIO_OK);
    wait_state(audio,APP_AUDIO_VOICE_WAITING);Sleep(120U);
    assert(app_audio_voice_read(audio,&snapshot)==APP_AUDIO_OK && !snapshot.captured_samples && !snapshot.tx_queued);
    assert(app_audio_voice_set_downstream(audio,8U,format)==APP_AUDIO_OK);
    assert(app_audio_voice_reply(audio,8U,false)==APP_AUDIO_OK);
    for(unsigned i=0;i<8U;++i)assert(app_audio_voice_push(audio,8U,packet.data,packet.size)==APP_AUDIO_OK);
    assert(app_audio_voice_reply(audio,8U,true)==APP_AUDIO_OK);
    wait_state(audio,APP_AUDIO_VOICE_COMPLETE);
    assert(snapshot.played_samples==8U*1440U && !snapshot.captured_samples && !snapshot.tx_queued);
    assert(app_audio_destroy(&audio)==APP_AUDIO_OK && !audio);
    opus_encoder_destroy(encoder);
    puts("voice service: 3 codec turns, early capture <100ms, 1.4s first-word retention, negotiation, 6s local deadline, cancel, stale, bounded RX and teardown passed");
}
