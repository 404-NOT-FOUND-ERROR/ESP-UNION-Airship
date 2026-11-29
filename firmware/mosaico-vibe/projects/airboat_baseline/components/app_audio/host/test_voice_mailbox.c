// SPDX-License-Identifier: Apache-2.0
#include "app_audio_service.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

/* Deterministic handoff: a request arrives after the owner's loop timestamp
 * but before it takes the mailbox lock. The production mailbox and core run. */
static uint32_t clock_ms;
static struct app_audio owner;
static bool opened;
void app_audio_os_lock(app_audio_os_t *os) { (void)os; }
void app_audio_os_unlock(app_audio_os_t *os) { (void)os; }
uint32_t app_audio_os_now(void) { return clock_ms; }
void app_audio_os_report_voice(const app_audio_voice_snapshot_t *s) { (void)s; }
static app_audio_result_t begin_rate(void *context,bool playback,uint32_t rate)
{ (void)context; assert(!opened && !playback && rate==16000U); opened=true; return APP_AUDIO_OK; }
static app_audio_result_t read_pcm(void *context,int16_t *pcm,size_t count,size_t *done)
{ (void)context; assert(opened); memset(pcm,0,count*sizeof(*pcm)); *done=count; return APP_AUDIO_OK; }
static app_audio_result_t end(void *context)
{ (void)context; opened=false; return APP_AUDIO_OK; }
static void handoff(uint32_t requested)
{
    clock_ms=requested;
    assert(app_audio_voice_prepare(&owner,requested ? requested : 1U)==APP_AUDIO_OK);
    (void)app_audio_voice_service_step(&owner,requested-1U);
    assert(owner.voice_published.state==APP_AUDIO_VOICE_LISTENING);
    assert(owner.voice_published.error==APP_AUDIO_OK && opened);
    clock_ms=requested+APP_AUDIO_VOICE_LOCAL_WAIT_MS-1U;
    (void)app_audio_voice_service_step(&owner,clock_ms);
    assert(owner.voice_published.state==APP_AUDIO_VOICE_LISTENING);
    clock_ms=requested+APP_AUDIO_VOICE_LOCAL_WAIT_MS;
    (void)app_audio_voice_service_step(&owner,clock_ms);
    assert(owner.voice_published.state==APP_AUDIO_VOICE_ERROR);
    assert(owner.voice_published.error==APP_AUDIO_TIMEOUT && !opened);
}
int main(void)
{
    app_opus_handle_t codec=NULL; assert(app_opus_create(&codec)==APP_OPUS_OK);
    const app_audio_io_t io={.begin_rate=begin_rate,.read=read_pcm,.end=end};
    app_audio_voice_core_init(&owner.voice,&io,NULL,codec);
    handoff(1001U); handoff(0U); handoff(UINT32_MAX-2000U);
    assert(app_opus_destroy(&codec)==APP_OPUS_OK);
    puts("voice mailbox: request/owner clock handoff, exact deadline and clock wrap passed");
}
