// SPDX-License-Identifier: Apache-2.0
#define WIN32_LEAN_AND_MEAN
#include "remote_internal.h"
#include <windows.h>
#include <bcrypt.h>
#include <stdlib.h>

struct remote_os { CRITICAL_SECTION lock; HANDLE thread; void (*worker)(void *); void *context; };
remote_os_t *remote_os_create(void)
{
    remote_os_t *s = calloc(1, sizeof(*s));
    if (s) InitializeCriticalSection(&s->lock);
    return s;
}
void remote_os_lock(remote_os_t *s) { EnterCriticalSection(&s->lock); }
void remote_os_unlock(remote_os_t *s) { LeaveCriticalSection(&s->lock); }
static DWORD WINAPI run(void *context)
{
    remote_os_t *s = context; s->worker(s->context); return 0;
}
bool remote_os_start(remote_os_t *s, void (*worker)(void *), void *context)
{
    s->worker = worker; s->context = context;
    s->thread = CreateThread(NULL, 0, run, s, 0, NULL);
    return s->thread != NULL;
}
bool remote_os_join(remote_os_t *s) { return WaitForSingleObject(s->thread, 3000) == WAIT_OBJECT_0; }
void remote_os_destroy(remote_os_t *s)
{
    if (s->thread) CloseHandle(s->thread);
    DeleteCriticalSection(&s->lock); free(s);
}
void remote_os_pause(void) { Sleep(20); }
uint32_t remote_os_now(void) { return (uint32_t)GetTickCount64(); }
bool remote_os_random(void *out, size_t bytes)
{
    return BCryptGenRandom(NULL, out, (ULONG)bytes, BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
}
bool remote_os_simulated(void) { return true; }
void *remote_os_probe_storage(size_t bytes) { return calloc(1, bytes); }
