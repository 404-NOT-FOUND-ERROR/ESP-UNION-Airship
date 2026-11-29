// SPDX-License-Identifier: Apache-2.0
#include "app_audio.h"
#include <assert.h>
#include <stdio.h>
#include <windows.h>

static app_audio_snapshot_t snapshot;
static void idle(app_audio_handle_t handle)
{
    for(unsigned i=0;i<100U;++i){
        assert(app_audio_read(handle,&snapshot)==APP_AUDIO_OK);
        if(snapshot.state==APP_AUDIO_IDLE && !snapshot.pending)return;
        Sleep(20U);
    }
    assert(0 && "owner did not return to idle");
}
int main(void)
{
    app_audio_handle_t handle=NULL;
    assert(app_audio_create(NULL)==APP_AUDIO_INVALID_ARGUMENT);
    assert(app_audio_read(NULL,&snapshot)==APP_AUDIO_INVALID_ARGUMENT);
    assert(app_audio_post(NULL,APP_AUDIO_STOP)==APP_AUDIO_INVALID_ARGUMENT);
    assert(app_audio_destroy(NULL)==APP_AUDIO_INVALID_ARGUMENT);
    assert(app_audio_destroy(&handle)==APP_AUDIO_OK);
    for(unsigned cycle=0;cycle<20U;++cycle){
        assert(app_audio_create(&handle)==APP_AUDIO_OK);
        assert(app_audio_create(&handle)==APP_AUDIO_INVALID_ARGUMENT);
        assert(app_audio_post(handle,APP_AUDIO_PLAY)==APP_AUDIO_INVALID_STATE);
        assert(app_audio_post(handle,APP_AUDIO_RECORD)==APP_AUDIO_OK);
        const app_audio_result_t duplicate=app_audio_post(handle,APP_AUDIO_RECORD);
        assert(duplicate==APP_AUDIO_BUSY);
        Sleep(80U);
        assert(app_audio_read(handle,&snapshot)==APP_AUDIO_OK);
        assert(snapshot.state==APP_AUDIO_RECORDING && snapshot.simulated && snapshot.sample_count>0U);
        assert(app_audio_post(handle,APP_AUDIO_CLEAR)==APP_AUDIO_OK);
        assert(app_audio_post(handle,APP_AUDIO_STOP)==APP_AUDIO_OK);
        idle(handle);
        assert(!snapshot.ready && snapshot.sample_count==0U);
        assert(app_audio_post(handle,APP_AUDIO_RECORD)==APP_AUDIO_OK);
        Sleep(40U);
        assert(app_audio_destroy(&handle)==APP_AUDIO_OK && handle==NULL);
    }
    puts("audio service: API, priority CLEAR/STOP, one-slot admission and 20 active teardown cycles passed");
    return 0;
}
