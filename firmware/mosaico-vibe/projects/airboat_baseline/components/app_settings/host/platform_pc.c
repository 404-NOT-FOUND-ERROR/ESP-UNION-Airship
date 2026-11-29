// SPDX-License-Identifier: Apache-2.0
#include "settings_platform.h"
#include <windows.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
struct settings_os { CRITICAL_SECTION lock; HANDLE thread; void (*worker)(void *); void *context; };
settings_os_t *settings_os_create(void)
{
    settings_os_t *s = calloc(1, sizeof(*s));
    if (s) InitializeCriticalSection(&s->lock);
    return s;
}
void settings_os_lock(settings_os_t *s) { EnterCriticalSection(&s->lock); }
void settings_os_unlock(settings_os_t *s) { LeaveCriticalSection(&s->lock); }
static DWORD WINAPI run(LPVOID context)
{
    settings_os_t *s = context; s->worker(s->context); return 0;
}
bool settings_os_start(settings_os_t *s, void (*worker)(void *), void *context)
{
    s->worker = worker; s->context = context; s->thread = CreateThread(NULL, 0, run, s, 0, NULL);
    return s->thread != NULL;
}
bool settings_os_join(settings_os_t *s) { return WaitForSingleObject(s->thread, 2000U) == WAIT_OBJECT_0; }
void settings_os_destroy(settings_os_t *s)
{
    if (s->thread) CloseHandle(s->thread);
    DeleteCriticalSection(&s->lock); free(s);
}
void settings_os_pause(void) { Sleep(50U); }
uint32_t settings_os_now(void) { return (uint32_t)GetTickCount64(); }
bool settings_platform_load(uint8_t *volume, uint8_t *brightness, bool *wake)
{
    const char *path = getenv("AIRBOAT_SETTINGS_FILE");
    if (!path) return true; /* Explicit PC fixture; no real screen/codec/NVS. */
    FILE *f = fopen(path, "rb");
    if (!f) return true;
    unsigned v = 0U, b = 0U;
    bool ok = fscanf(f, "%u %u", &v, &b) == 2 && v <= 100U && b >= 5U && b <= 100U;
    unsigned enabled = 0U;
    const int columns = fscanf(f, "%u", &enabled);
    if (columns == 1) { ok = ok && enabled <= 1U; *wake = enabled != 0U; }
    fclose(f);
    if (ok) { *volume = (uint8_t)v; *brightness = (uint8_t)b; }
    return ok;
}
bool settings_platform_save(uint8_t volume, uint8_t brightness, bool wake)
{
    const char *path = getenv("AIRBOAT_SETTINGS_FILE");
    if (!path) return true;
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    const bool ok = fprintf(f, "%u %u %u\n", volume, brightness, wake ? 1U : 0U) > 0;
    return fclose(f) == 0 && ok;
}
bool settings_platform_brightness(uint8_t percent) { return percent >= 5U && percent <= 100U; }
bool settings_platform_simulated(void) { return true; }

bool settings_platform_motion_load(app_motion_profile_t *out)
{
    const char *path=getenv("AIRBOAT_MOTION_PROFILE_FILE");
    if (!path) return true;
    FILE *f=fopen(path,"rb");
    if (!f) return true;
    uint8_t data[APP_MOTION_PROFILE_BYTES];
    const size_t size=fread(data,1,sizeof(data),f);
    const int extra=fgetc(f);
    fclose(f);
    return size==sizeof(data) && extra==EOF && app_motion_profile_decode(data,out);
}
bool settings_platform_motion_save(const app_motion_profile_t *profile)
{
    const char *path=getenv("AIRBOAT_MOTION_PROFILE_FILE");
    if (!path) return true;
    uint8_t data[APP_MOTION_PROFILE_BYTES],verify[APP_MOTION_PROFILE_BYTES];
    if (!app_motion_profile_encode(profile,data)) return false;
    FILE *f=fopen(path,"wb");
    if (!f) return false;
    const bool written=fwrite(data,1,sizeof(data),f)==sizeof(data);
    if (fclose(f)!=0 || !written) return false;
    f=fopen(path,"rb");
    if (!f) return false;
    const bool ok=fread(verify,1,sizeof(verify),f)==sizeof(verify) && memcmp(data,verify,sizeof(data))==0;
    fclose(f);
    return ok;
}
