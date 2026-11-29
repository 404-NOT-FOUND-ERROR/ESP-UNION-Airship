// SPDX-License-Identifier: Apache-2.0
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <assert.h>
#include <stdio.h>
#include "display_io_guard.h"
#include "esp_lcd_panel_interface.h"
#include "freertos/semphr.h"

static volatile LONG active, draws, brightness_calls, fail_create, hold_draw, failing_draw;
static HANDLE entered, release_draw, lock_handle;
SemaphoreHandle_t xSemaphoreCreateMutexStatic(StaticSemaphore_t *s)
{
    if (fail_create) return NULL;
    s->handle = CreateSemaphoreW(NULL, 1, 1, NULL);
    lock_handle = s->handle;
    return s->handle ? s : NULL;
}
int xSemaphoreTake(SemaphoreHandle_t s, TickType_t ticks)
{ return WaitForSingleObject(s->handle, ticks) == WAIT_OBJECT_0; }
int xSemaphoreGive(SemaphoreHandle_t s)
{ return ReleaseSemaphore(s->handle, 1, NULL) != 0; }

static esp_err_t draw(esp_lcd_panel_t *p, int x0, int y0, int x1, int y1, const void *pixels)
{
    (void)p; (void)x0; (void)y0; (void)x1; (void)y1; (void)pixels;
    assert(InterlockedIncrement(&active) == 1);
    InterlockedIncrement(&draws);
    if (hold_draw) {
        SetEvent(entered);
        assert(WaitForSingleObject(release_draw, 2000) == WAIT_OBJECT_0);
    } else Sleep(1);
    InterlockedDecrement(&active);
    return failing_draw ? ESP_ERR_INVALID_ARG : ESP_OK;
}
static esp_err_t brightness(int percent)
{
    assert(InterlockedIncrement(&active) == 1);
    InterlockedIncrement(&brightness_calls);
    Sleep(1);
    InterlockedDecrement(&active);
    return percent == 23 ? ESP_ERR_INVALID_ARG : ESP_OK;
}
static DWORD WINAPI rendering(void *context)
{
    esp_lcd_panel_t *p = context;
    for (unsigned n = 0; n < (hold_draw ? 1U : 120U); ++n)
        assert(p->draw_bitmap(p, 0, 0, 480, 32, p) == ESP_OK);
    return 0;
}

int main(void)
{
    esp_lcd_panel_t panel = {.draw_bitmap = draw};
    assert(display_io_guard_brightness(20) == ESP_ERR_INVALID_STATE);
    assert(display_io_guard_install(NULL, brightness) == ESP_ERR_INVALID_ARG);
    assert(display_io_guard_install(&panel, NULL) == ESP_ERR_INVALID_ARG);
    fail_create = 1;
    assert(display_io_guard_install(&panel, brightness) == ESP_ERR_NO_MEM);
    assert(panel.draw_bitmap == draw);
    fail_create = 0;
    assert(display_io_guard_install(&panel, brightness) == ESP_OK);
    assert(display_io_guard_install(&panel, brightness) == ESP_ERR_INVALID_STATE);
    esp_lcd_panel_t other = {0};
    assert(panel.draw_bitmap(&other, 0, 0, 1, 1, &other) == ESP_ERR_INVALID_STATE);
    puts("PASS install failure/retry, identity and repeated install");

    HANDLE thread = CreateThread(NULL, 0, rendering, &panel, 0, NULL);
    assert(thread);
    unsigned completed = 0;
    for (unsigned n = 0; n < 120; ++n) {
        esp_err_t result = display_io_guard_brightness(20);
        assert(result == ESP_OK || result == ESP_ERR_TIMEOUT);
        if (result == ESP_OK) ++completed;
    }
    assert(WaitForSingleObject(thread, 10000) == WAIT_OBJECT_0);
    CloseHandle(thread);
    assert(draws == 120 && completed > 0 && brightness_calls > 0 && active == 0);
    puts("PASS concurrent draw and brightness never overlap");

    assert(display_io_guard_brightness(23) == ESP_ERR_INVALID_ARG);
    assert(display_io_guard_brightness(20) == ESP_OK);
    failing_draw = 1;
    assert(panel.draw_bitmap(&panel, 0, 0, 1, 1, &panel) == ESP_ERR_INVALID_ARG);
    failing_draw = 0;
    assert(display_io_guard_brightness(20) == ESP_OK);
    puts("PASS driver errors propagate and release the guard");

    entered = CreateEventW(NULL, FALSE, FALSE, NULL);
    release_draw = CreateEventW(NULL, FALSE, FALSE, NULL);
    hold_draw = 1;
    thread = CreateThread(NULL, 0, rendering, &panel, 0, NULL);
    assert(thread && WaitForSingleObject(entered, 2000) == WAIT_OBJECT_0);
    const LONG count = brightness_calls;
    assert(display_io_guard_brightness(20) == ESP_ERR_TIMEOUT);
    assert(brightness_calls == count);
    SetEvent(release_draw);
    assert(WaitForSingleObject(thread, 2000) == WAIT_OBJECT_0);
    assert(display_io_guard_brightness(20) == ESP_OK);
    CloseHandle(thread); CloseHandle(entered); CloseHandle(release_draw); CloseHandle(lock_handle);
    puts("PASS busy panel returns timeout and a later settings retry succeeds");
    return 0;
}
