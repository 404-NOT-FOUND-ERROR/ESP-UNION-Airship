// SPDX-License-Identifier: Apache-2.0
/* C1 regression creates the legacy session without an audio owner. */
#include "host_runtime.h"
#include "app_audio_voice.h"
#include "voice_fixture.h"
#include <assert.h>
host_voice_fixture_t host_voice_fixture;
app_audio_result_t app_audio_voice_start(app_audio_handle_t a,uint32_t g,app_opus_format_t f)
{
    assert(a && g && f.sample_rate==24000U && host_voice_fixture.enabled);
    ++host_voice_fixture.begins;
    host_voice_fixture.snapshot=(app_audio_voice_snapshot_t){.generation=g,.state=APP_AUDIO_VOICE_LISTENING};
    return APP_AUDIO_OK;
}
app_audio_result_t app_audio_voice_prepare(app_audio_handle_t a,uint32_t g)
{ return app_audio_voice_start(a,g,(app_opus_format_t){24000U,60U}); }
app_audio_result_t app_audio_voice_prepare_reply(app_audio_handle_t a,uint32_t g)
{
    const app_audio_result_t result=app_audio_voice_prepare(a,g);
    host_voice_fixture.snapshot.state=APP_AUDIO_VOICE_WAITING; return result;
}
app_audio_result_t app_audio_voice_set_downstream(app_audio_handle_t a,uint32_t g,app_opus_format_t f)
{ assert(a && g==host_voice_fixture.snapshot.generation && f.sample_rate==24000U);return APP_AUDIO_OK; }
app_audio_result_t app_audio_voice_finish(app_audio_handle_t a,uint32_t g)
{ (void)a;(void)g;assert(0);return APP_AUDIO_INVALID_STATE; }
app_audio_result_t app_audio_voice_cancel(app_audio_handle_t a,uint32_t g)
{
    assert(a && g && host_voice_fixture.enabled); ++host_voice_fixture.cancels;
    host_voice_fixture.snapshot.state=APP_AUDIO_VOICE_CANCELLED; return APP_AUDIO_OK;
}
app_audio_result_t app_audio_voice_read(app_audio_handle_t a,app_audio_voice_snapshot_t *s)
{ assert(a && s && host_voice_fixture.enabled); *s=host_voice_fixture.snapshot; return APP_AUDIO_OK; }
app_audio_result_t app_audio_voice_take(app_audio_handle_t a,uint32_t g,app_opus_packet_t *p)
{ assert(a && g && p && host_voice_fixture.enabled); return APP_AUDIO_EMPTY; }
app_audio_result_t app_audio_voice_reply(app_audio_handle_t a,uint32_t g,bool end)
{ (void)a;(void)g;(void)end;assert(0);return APP_AUDIO_INVALID_STATE; }
app_audio_result_t app_audio_voice_push(app_audio_handle_t a,uint32_t g,const uint8_t *p,size_t size)
{ (void)a;(void)g;(void)p;(void)size;assert(0);return APP_AUDIO_INVALID_STATE; }
esp_err_t esp_xiaozhi_chat_send_start_listening(esp_xiaozhi_chat_handle_t c,int m)
{ assert(c && m==ESP_XIAOZHI_CHAT_LISTENING_MODE_AUTO && host_voice_fixture.enabled); return ESP_OK; }
esp_err_t esp_xiaozhi_chat_send_stop_listening(esp_xiaozhi_chat_handle_t c)
{ assert(c && host_voice_fixture.enabled && host_voice_fixture.snapshot.state==APP_AUDIO_VOICE_WAITING);return ESP_OK; }
esp_err_t esp_xiaozhi_chat_send_audio_data(esp_xiaozhi_chat_handle_t c,const char *d,size_t size)
{ assert(c && d && size==3U && (uint8_t)d[0]==0xf8 && host_voice_fixture.enabled);return ESP_OK; }
esp_err_t esp_xiaozhi_chat_send_abort_speaking(esp_xiaozhi_chat_handle_t c,esp_xiaozhi_chat_abort_speaking_reason_t reason)
{ assert(c);(void)reason;++host_voice_fixture.aborts;return ESP_OK; }
