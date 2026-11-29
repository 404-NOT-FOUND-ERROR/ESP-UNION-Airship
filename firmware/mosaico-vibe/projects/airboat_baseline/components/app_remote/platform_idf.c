// SPDX-License-Identifier: Apache-2.0
#include "remote_internal.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <stdlib.h>

struct remote_os { SemaphoreHandle_t lock, exited; void (*worker)(void *); void *context; };
remote_os_t *remote_os_create(void)
{
    remote_os_t *s = calloc(1, sizeof(*s));
    if (!s) return NULL;
    s->lock = xSemaphoreCreateMutex(); s->exited = xSemaphoreCreateBinary();
    if (!s->lock || !s->exited) { remote_os_destroy(s); return NULL; }
    return s;
}
void remote_os_lock(remote_os_t *s) { xSemaphoreTake(s->lock, portMAX_DELAY); }
void remote_os_unlock(remote_os_t *s) { xSemaphoreGive(s->lock); }
static void run(void *context)
{
    remote_os_t *s = context;
    s->worker(s->context); xSemaphoreGive(s->exited); vTaskDelete(NULL);
}
bool remote_os_start(remote_os_t *s, void (*worker)(void *), void *context)
{
    s->worker = worker; s->context = context;
    return xTaskCreate(run, "ab_remote", 4096U, s, 2U, NULL) == pdPASS;
}
bool remote_os_join(remote_os_t *s) { return xSemaphoreTake(s->exited, pdMS_TO_TICKS(3000U)) == pdTRUE; }
void remote_os_destroy(remote_os_t *s)
{
    if (s->lock) vSemaphoreDelete(s->lock);
    if (s->exited) vSemaphoreDelete(s->exited);
    free(s);
}
void remote_os_pause(void) { vTaskDelay(pdMS_TO_TICKS(20U)); }
uint32_t remote_os_now(void) { return (uint32_t)(esp_timer_get_time()/1000); }
bool remote_os_random(void *out, size_t bytes) { esp_fill_random(out, bytes); return true; }
bool remote_os_simulated(void) { return false; }
void *remote_os_probe_storage(size_t bytes)
{
    return heap_caps_calloc(1, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}
