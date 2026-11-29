// SPDX-License-Identifier: Apache-2.0
#include "session_voice.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static struct {
    app_audio_voice_snapshot_t audio;
    unsigned starts, stops, sent, replies, ends, pushes, finishes, wire_order;
    bool full;
} fake;
static session_voice_t voice;
static app_xiaozhi_snapshot_t snapshot;
static const uint8_t payload[]={0xf8,0xff,0xfe};
app_audio_result_t app_audio_voice_start(app_audio_handle_t a,uint32_t g,app_opus_format_t f)
{
    assert(a && f.sample_rate==24000 && f.frame_ms==60);
    fake.audio=(app_audio_voice_snapshot_t){.generation=g,.state=APP_AUDIO_VOICE_LISTENING};return APP_AUDIO_OK;
}
app_audio_result_t app_audio_voice_prepare(app_audio_handle_t a,uint32_t g)
{ return app_audio_voice_start(a,g,(app_opus_format_t){24000U,60U}); }
app_audio_result_t app_audio_voice_prepare_reply(app_audio_handle_t a,uint32_t g)
{
    assert(a && g);fake.audio=(app_audio_voice_snapshot_t){.generation=g,
        .state=APP_AUDIO_VOICE_WAITING,.tx_finished=true};return APP_AUDIO_OK;
}
app_audio_result_t app_audio_voice_set_downstream(app_audio_handle_t a,uint32_t g,app_opus_format_t f)
{ assert(a && g==fake.audio.generation && f.sample_rate==24000U && f.frame_ms==60U);return APP_AUDIO_OK; }
app_audio_result_t app_audio_voice_finish(app_audio_handle_t a,uint32_t g)
{ assert(a && g==fake.audio.generation);++fake.finishes;fake.audio.state=APP_AUDIO_VOICE_FINISHING;return APP_AUDIO_OK; }
app_audio_result_t app_audio_voice_cancel(app_audio_handle_t a,uint32_t g)
{ assert(a);if(g!=fake.audio.generation)return APP_AUDIO_STALE;fake.audio.state=APP_AUDIO_VOICE_CANCELLED;return APP_AUDIO_OK; }
app_audio_result_t app_audio_voice_read(app_audio_handle_t a,app_audio_voice_snapshot_t *out)
{ assert(a && out);*out=fake.audio;return APP_AUDIO_OK; }
app_audio_result_t app_audio_voice_take(app_audio_handle_t a,uint32_t g,app_opus_packet_t *out)
{
    assert(a && g==fake.audio.generation && fake.audio.state!=APP_AUDIO_VOICE_COMPLETE);
    if(!fake.audio.tx_queued)return APP_AUDIO_EMPTY;
    --fake.audio.tx_queued;out->generation=g;out->size=sizeof(payload);memcpy(out->data,payload,sizeof(payload));return APP_AUDIO_OK;
}
app_audio_result_t app_audio_voice_reply(app_audio_handle_t a,uint32_t g,bool end)
{
    assert(a && g==fake.audio.generation);
    if(end){++fake.ends;fake.audio.input_finished=true;}
    else {++fake.replies;fake.audio.state=APP_AUDIO_VOICE_PLAYING;}
    return APP_AUDIO_OK;
}
app_audio_result_t app_audio_voice_push(app_audio_handle_t a,uint32_t g,const uint8_t *p,size_t size)
{ assert(a && g==fake.audio.generation && p && size);++fake.pushes;return fake.full ? APP_AUDIO_FULL : APP_AUDIO_OK; }
esp_err_t esp_xiaozhi_chat_send_start_listening(esp_xiaozhi_chat_handle_t c,int mode)
{ assert(c && mode==ESP_XIAOZHI_CHAT_LISTENING_MODE_AUTO);++fake.starts;fake.wire_order=fake.wire_order*10U+1U;return ESP_OK; }
esp_err_t esp_xiaozhi_chat_send_stop_listening(esp_xiaozhi_chat_handle_t c)
{ assert(c && fake.audio.tx_finished && !fake.audio.tx_queued);++fake.stops;fake.wire_order=fake.wire_order*10U+3U;return ESP_OK; }
esp_err_t esp_xiaozhi_chat_send_audio_data(esp_xiaozhi_chat_handle_t c,const char *p,size_t size)
{ assert(c && p && size && !atomic_load(&voice.speech_ended));++fake.sent;fake.wire_order=fake.wire_order*10U+2U;return ESP_OK; }

static void reset(uint32_t now)
{
    memset(&fake,0,sizeof(fake));memset(&voice,0,sizeof(voice));
    session_voice_init(&voice,(app_audio_handle_t)&fake);
    snapshot=(app_xiaozhi_snapshot_t){.state=APP_XIAOZHI_CHECKED,.sample_rate=24000,.frame_ms=60,.websocket=true};
    session_voice_action(&voice,&snapshot,APP_XIAOZHI_VOICE_START,now);
}
static void listen(uint32_t now)
{
    assert(session_voice_step(&voice,&fake,&snapshot,now)==ESP_OK);
    assert(snapshot.voice_state==APP_XIAOZHI_VOICE_LISTENING);
    assert(session_voice_step(&voice,&fake,&snapshot,now+20U)==ESP_OK);
    assert(snapshot.voice_state==APP_XIAOZHI_VOICE_LISTENING);
    session_voice_packet(&voice,payload,sizeof(payload));assert(!fake.pushes);
}
static void tts(esp_xiaozhi_chat_tts_state_kind_t kind)
{ const esp_xiaozhi_chat_tts_state_t event={.state=kind};session_voice_tts(&voice,&event); }
static void auto_round(uint32_t now,bool recognized)
{
    listen(now);
    fake.audio.tx_queued=3U;
    assert(session_voice_step(&voice,&fake,&snapshot,now+40U)==ESP_OK);
    assert(fake.sent==3U);
    if(recognized) {
        session_voice_recognized(&voice);session_voice_recognized(&voice);
        assert(fake.finishes==1U);
        fake.audio.tx_queued=7U;
        assert(session_voice_step(&voice,&fake,&snapshot,now+60U)==ESP_OK);
        assert(fake.sent==3U && snapshot.voice_state==APP_XIAOZHI_VOICE_THINKING);
    }
    tts(ESP_XIAOZHI_CHAT_TTS_STATE_START);tts(ESP_XIAOZHI_CHAT_TTS_STATE_START);
    assert(fake.replies==1U);
    session_voice_packet(&voice,payload,sizeof(payload));assert(fake.pushes==1U);
    assert(session_voice_step(&voice,&fake,&snapshot,now+80U)==ESP_OK);
    assert(snapshot.voice_state==APP_XIAOZHI_VOICE_SPEAKING && fake.sent==3U && !fake.stops);
    tts(ESP_XIAOZHI_CHAT_TTS_STATE_STOP);
    assert(fake.ends==1U);
    session_voice_packet(&voice,payload,sizeof(payload));assert(fake.pushes==1U);
    fake.audio.played_samples=1440U;fake.audio.state=APP_AUDIO_VOICE_DRAINING;
    assert(session_voice_step(&voice,&fake,&snapshot,now+100U)==ESP_OK && !snapshot.completed_turns);
    assert(snapshot.voice_state==APP_XIAOZHI_VOICE_DRAINING);
    fake.audio.state=APP_AUDIO_VOICE_COMPLETE;
    assert(session_voice_step(&voice,&fake,&snapshot,now+120U)==ESP_OK && snapshot.completed_turns==1U);
    assert(voice.resuming && snapshot.voice_state==APP_XIAOZHI_VOICE_PREPARING);
    assert(session_voice_step(&voice,&fake,&snapshot,now+300U)==ESP_OK && fake.starts==1U);
    assert(session_voice_step(&voice,&fake,&snapshot,now+320U)==ESP_OK && fake.starts==2U);
    assert(session_voice_step(&voice,&fake,&snapshot,now+340U)==ESP_OK && snapshot.voice_state==APP_XIAOZHI_VOICE_LISTENING);
    assert(snapshot.completed_turns==1U && snapshot.voice_generation==2U);
}
static void scene_prompt_round(bool one_shot)
{
    memset(&fake,0,sizeof(fake));memset(&voice,0,sizeof(voice));
    session_voice_init(&voice,(app_audio_handle_t)&fake);
    snapshot=(app_xiaozhi_snapshot_t){.state=APP_XIAOZHI_CONNECTING,
        .sample_rate=24000,.frame_ms=60,.websocket=true};
    static const uint8_t frames[]={3,0,0xf8,0xff,0xfe,3,0,0xf8,0xff,0xfe};
    const app_xiaozhi_prompt_t prompt={.data=frames,.size=sizeof(frames),.one_shot=one_shot};
    const app_xiaozhi_prompt_t truncated={.data=frames,.size=sizeof(frames)-1U};
    assert(session_voice_prompt_valid(&prompt) && !session_voice_prompt_valid(&truncated));
    assert(session_voice_prime_reply(&voice,100U)==APP_AUDIO_OK);
    session_voice_prompt(&voice,&snapshot,&prompt,100U);
    assert(session_voice_step(&voice,&fake,&snapshot,200U)==ESP_OK && !fake.starts && !fake.sent);
    snapshot.state=APP_XIAOZHI_CHECKED;
    fake.audio.pending=true;
    assert(session_voice_step(&voice,&fake,&snapshot,280U)==ESP_OK && !fake.starts);
    fake.audio.pending=false;
    assert(session_voice_step(&voice,&fake,&snapshot,300U)==ESP_OK && fake.starts==1U);
    assert(snapshot.voice_state==APP_XIAOZHI_VOICE_SENDING);
    assert(session_voice_step(&voice,&fake,&snapshot,320U)==ESP_OK && fake.sent==1U);
    assert(session_voice_step(&voice,&fake,&snapshot,360U)==ESP_OK && fake.sent==1U);
    assert(session_voice_step(&voice,&fake,&snapshot,380U)==ESP_OK && fake.sent==2U);
    assert(session_voice_step(&voice,&fake,&snapshot,440U)==ESP_OK && fake.wire_order==1223U);
    assert(snapshot.voice_state==APP_XIAOZHI_VOICE_THINKING && !fake.finishes);
    session_voice_recognized(&voice);assert(!fake.finishes);
    assert(session_voice_step(&voice,&fake,&snapshot,8439U)==ESP_OK);
    assert(session_voice_step(&voice,&fake,&snapshot,8440U)==ESP_ERR_TIMEOUT);
    assert(!strcmp(voice.failure_stage,"scene_reply_deadline"));
    tts(ESP_XIAOZHI_CHAT_TTS_STATE_START);
    session_voice_packet(&voice,payload,sizeof(payload));tts(ESP_XIAOZHI_CHAT_TTS_STATE_STOP);
    assert(session_voice_step(&voice,&fake,&snapshot,8460U)==ESP_OK && fake.sent==2U && fake.stops==1U);
    fake.audio.state=APP_AUDIO_VOICE_COMPLETE;
    assert(session_voice_step(&voice,&fake,&snapshot,8480U)==ESP_OK && snapshot.completed_turns==1U);
    assert(session_voice_step(&voice,&fake,&snapshot,8680U)==ESP_OK && !voice.prompt);
    assert(fake.starts==(one_shot ? 1U : 2U));
    assert((snapshot.voice_state==APP_XIAOZHI_VOICE_COMPLETE)==one_shot);
    session_voice_silence(&voice);
}
int main(void)
{
    reset(0U);listen(0U);
    voice.handoff_generation=snapshot.voice_generation;
    tts(ESP_XIAOZHI_CHAT_TTS_STATE_START);
    session_voice_packet(&voice,payload,sizeof(payload));
    tts(ESP_XIAOZHI_CHAT_TTS_STATE_STOP);
    fake.audio.state=APP_AUDIO_VOICE_DRAINING;
    assert(session_voice_step(&voice,&fake,&snapshot,100U)==ESP_OK && !snapshot.completed_turns);
    fake.audio.state=APP_AUDIO_VOICE_COMPLETE;
    assert(session_voice_step(&voice,&fake,&snapshot,120U)==ESP_OK);
    assert(snapshot.voice_state==APP_XIAOZHI_VOICE_COMPLETE && snapshot.completed_turns==1U);
    assert(session_voice_step(&voice,&fake,&snapshot,500U)==ESP_OK && fake.starts==1U);
    puts("PASS device handoff waits for audio drain and does not relisten or upload music");
    scene_prompt_round(false);
    scene_prompt_round(true);
    reset(0U);auto_round(0U,true);
    reset(UINT32_MAX-200U);auto_round(UINT32_MAX-200U,false);
    reset(0U);listen(0U);
    session_voice_action(&voice,&snapshot,APP_XIAOZHI_VOICE_FINISH,50U);
    fake.audio.tx_queued=7U;fake.audio.tx_finished=true;fake.audio.state=APP_AUDIO_VOICE_WAITING;
    assert(session_voice_step(&voice,&fake,&snapshot,100U)==ESP_OK && fake.sent==4U && !fake.stops);
    assert(session_voice_step(&voice,&fake,&snapshot,120U)==ESP_OK && fake.sent==7U && fake.stops==1U);
    assert(session_voice_step(&voice,&fake,&snapshot,45200U)==ESP_ERR_TIMEOUT);
    reset(0U);listen(0U);tts(ESP_XIAOZHI_CHAT_TTS_STATE_START);fake.full=true;
    session_voice_packet(&voice,payload,sizeof(payload));
    assert(session_voice_step(&voice,&fake,&snapshot,300U)==ESP_ERR_NO_MEM);
    session_voice_silence(&voice);assert(fake.audio.state==APP_AUDIO_VOICE_CANCELLED);
    session_voice_packet(&voice,payload,sizeof(payload));assert(fake.pushes==1U);
    reset(0U);snapshot.websocket=false;
    assert(session_voice_step(&voice,&fake,&snapshot,1U)==ESP_ERR_NOT_SUPPORTED && !fake.starts);
    reset(0U);snapshot.state=APP_XIAOZHI_CONNECTING;
    assert(session_voice_step(&voice,&fake,&snapshot,5999U)==ESP_OK);
    assert(session_voice_step(&voice,&fake,&snapshot,6000U)==ESP_ERR_TIMEOUT);
    reset(0U);listen(0U);session_voice_recognized(&voice);
    assert(session_voice_step(&voice,&fake,&snapshot,100U)==ESP_OK);
    assert(session_voice_step(&voice,&fake,&snapshot,45200U)==ESP_ERR_TIMEOUT);
    reset(0U);auto_round(0U,true);session_voice_silence(&voice);
    snapshot.voice_state=APP_XIAOZHI_VOICE_CANCELLED;
    assert(session_voice_step(&voice,&fake,&snapshot,500U)==ESP_OK && fake.starts==2U);
    reset(0U);listen(0U);tts(ESP_XIAOZHI_CHAT_TTS_STATE_START);
    assert(session_voice_step(&voice,&fake,&snapshot,100U)==ESP_OK);
    assert(session_voice_step(&voice,&fake,&snapshot,20200U)==ESP_ERR_TIMEOUT);
    puts("voice protocol: scene relisten and one-shot drain, wire AUTO, STT/TTS endpoint, late-tail discard, wrap, ordered fallback, timeout, bounded RX, cancel");
}
