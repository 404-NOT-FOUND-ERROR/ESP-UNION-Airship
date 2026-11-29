// SPDX-License-Identifier: Apache-2.0
#include "app_audio_platform.h"
#include "app_audio_wake.h"
#include <stdlib.h>
#ifdef _WIN32
#include <windows.h>
struct app_audio_os {
    SRWLOCK lock;
    HANDLE thread;
    void (*worker)(void *);
    void *context;
};
static DWORD WINAPI run(LPVOID context)
{
    app_audio_os_t *os = context;
    os->worker(os->context);
    return 0U;
}
app_audio_os_t *app_audio_os_create(void)
{
    app_audio_os_t *os = calloc(1U, sizeof(*os));
    if (os != NULL) InitializeSRWLock(&os->lock);
    return os;
}
void app_audio_os_lock(app_audio_os_t *os) { AcquireSRWLockExclusive(&os->lock); }
void app_audio_os_unlock(app_audio_os_t *os) { ReleaseSRWLockExclusive(&os->lock); }
bool app_audio_os_start(app_audio_os_t *os, void (*worker)(void *), void *context)
{
    os->worker = worker;
    os->context = context;
    os->thread = CreateThread(NULL, 0U, run, os, 0U, NULL);
    return os->thread != NULL;
}
bool app_audio_os_join(app_audio_os_t *os) { return WaitForSingleObject(os->thread, 1500U) == WAIT_OBJECT_0; }
void app_audio_os_destroy(app_audio_os_t *os)
{
    if (os->thread != NULL) CloseHandle(os->thread);
    free(os);
}
void app_audio_os_pause(bool io_paced)
{
    if (io_paced) Sleep(0U);
    else Sleep(20U);
}
uint32_t app_audio_os_now(void) { return (uint32_t)GetTickCount64(); }
void app_audio_os_report(const app_audio_snapshot_t *snapshot) { (void)snapshot; }
void app_audio_os_report_voice(const app_audio_voice_snapshot_t *snapshot) { (void)snapshot; }
void app_audio_os_report_wake(const app_audio_wake_snapshot_t *snapshot) { (void)snapshot; }
#else
#error "AirBoat PC audio adapter currently supports the Windows project host."
#endif
