// SPDX-License-Identifier: Apache-2.0
#include "settings_platform.h"
#include "app_display.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "nvs.h"
#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <stdlib.h>
#include <string.h>

struct settings_os { SemaphoreHandle_t lock, exited; void (*worker)(void *); void *context; };
settings_os_t *settings_os_create(void)
{
    settings_os_t *s = calloc(1, sizeof(*s));
    if (!s) return NULL;
    s->lock = xSemaphoreCreateMutex(); s->exited = xSemaphoreCreateBinary();
    if (!s->lock || !s->exited) { settings_os_destroy(s); return NULL; }
    return s;
}
void settings_os_lock(settings_os_t *s) { xSemaphoreTake(s->lock, portMAX_DELAY); }
void settings_os_unlock(settings_os_t *s) { xSemaphoreGive(s->lock); }
static void run(void *context)
{
    settings_os_t *s = context; s->worker(s->context); xSemaphoreGive(s->exited); vTaskDelete(NULL);
}
bool settings_os_start(settings_os_t *s, void (*worker)(void *), void *context)
{
    s->worker = worker; s->context = context;
    return xTaskCreate(run, "ab_settings", 4096U, s, 1U, NULL) == pdPASS;
}
bool settings_os_join(settings_os_t *s) { return xSemaphoreTake(s->exited, pdMS_TO_TICKS(2000U)) == pdTRUE; }
void settings_os_destroy(settings_os_t *s)
{
    if (s->lock) vSemaphoreDelete(s->lock);
    if (s->exited) vSemaphoreDelete(s->exited);
    free(s);
}
void settings_os_pause(void) { vTaskDelay(pdMS_TO_TICKS(50U)); }
uint32_t settings_os_now(void) { return (uint32_t)(esp_timer_get_time() / 1000LL); }
bool settings_platform_load(uint8_t *volume, uint8_t *brightness, bool *wake)
{
    nvs_handle_t nvs;
    esp_err_t err = nvs_open("ab_ui", NVS_READONLY, &nvs);
    if (err == ESP_ERR_NVS_NOT_FOUND) return true;
    if (err != ESP_OK) return false;
    uint16_t levels = 0U;
    err = nvs_get_u16(nvs, "levels", &levels);
    if (err == ESP_OK) { *volume = (uint8_t)levels; *brightness = (uint8_t)(levels >> 8U); }
    else if (err != ESP_ERR_NVS_NOT_FOUND) { nvs_close(nvs); return false; }
    uint8_t enabled = 0U;
    err = nvs_get_u8(nvs, "wake", &enabled);
    nvs_close(nvs);
    if (err == ESP_ERR_NVS_NOT_FOUND) return true; /* Prior versions default off. */
    if (err != ESP_OK || enabled > 1U) return false;
    *wake = enabled != 0U;
    return true;
}
bool settings_platform_save(uint8_t volume, uint8_t brightness, bool wake)
{
    nvs_handle_t nvs;
    if (nvs_open("ab_ui", NVS_READWRITE, &nvs) != ESP_OK) return false;
    esp_err_t err = nvs_set_u16(nvs, "levels", (uint16_t)(volume | (uint16_t)brightness << 8U));
    if (err == ESP_OK) err = nvs_set_u8(nvs, "wake", wake ? 1U : 0U);
    if (err == ESP_OK) err = nvs_commit(nvs);
    nvs_close(nvs);
    if (err == ESP_OK) ESP_LOGI("app_settings", "saved volume=%u%% brightness=%u%% wake=%u", volume, brightness, wake);
    return err == ESP_OK;
}
bool settings_platform_brightness(uint8_t percent) { return app_display_set_brightness(percent) == ESP_OK; }
bool settings_platform_simulated(void) { return false; }

bool settings_platform_motion_load(app_motion_profile_t *out)
{
    nvs_handle_t nvs;
    esp_err_t err=nvs_open("ab_body",NVS_READONLY,&nvs);
    if (err==ESP_ERR_NVS_NOT_FOUND) return true;
    if (err!=ESP_OK) return false;
    uint8_t data[APP_MOTION_PROFILE_BYTES];
    size_t size=sizeof(data);
    err=nvs_get_blob(nvs,"profile",data,&size);
    nvs_close(nvs);
    if (err==ESP_ERR_NVS_NOT_FOUND) return true;
    if(err!=ESP_OK || size!=sizeof(data) || !app_motion_profile_decode(data,out))return false;
#if CONFIG_AIRBOAT_ADOPT_ACCEPTED_NEUTRAL
    /* The user explicitly accepted this mount as balanced. Persist its measured
     * reference once; moving/rebooting the device never teaches another zero. */
    if(data[2]<3U && app_motion_profile_ready(out)) {
        out->neutral_roll_deg=CONFIG_AIRBOAT_ACCEPTED_NEUTRAL_ROLL_DEG;
        out->neutral_pitch_deg=CONFIG_AIRBOAT_ACCEPTED_NEUTRAL_PITCH_DEG;
        if(!settings_platform_motion_save(out))return false;
        ESP_LOGI("app_settings","accepted balanced installation saved as V3; roll=%d pitch=%d",
            out->neutral_roll_deg,out->neutral_pitch_deg);
    }
#endif
#if CONFIG_AIRBOAT_ADOPT_ACCEPTED_FOLLOW
    if(app_motion_profile_adopt_follow(out,1,2)) {
        if(!settings_platform_motion_save(out))return false;
        ESP_LOGI("app_settings","accepted follow directions saved: camera=bow up=negative");
    }
#endif
#if CONFIG_AIRBOAT_ADOPT_ACCEPTED_MOTOR_ROLES
    if(app_motion_profile_adopt_airframe(out)) {
        if(!settings_platform_motion_save(out))return false;
        ESP_LOGI("app_settings","accepted motor roles saved: M1=yaw M2=lift M3=forward");
    }
#endif
    ESP_LOGI("app_settings","installation neutral roll=%d pitch=%d mount=%u camera=%u up=%u",
        out->neutral_roll_deg,out->neutral_pitch_deg,out->mount,out->follow_camera,out->follow_head);
    return true;
}
bool settings_platform_motion_save(const app_motion_profile_t *profile)
{
    uint8_t data[APP_MOTION_PROFILE_BYTES], verify[APP_MOTION_PROFILE_BYTES];
    if (!app_motion_profile_encode(profile,data)) return false;
    nvs_handle_t nvs;
    if (nvs_open("ab_body",NVS_READWRITE,&nvs)!=ESP_OK) return false;
    esp_err_t err=nvs_set_blob(nvs,"profile",data,sizeof(data));
    if (err==ESP_OK) err=nvs_commit(nvs);
    size_t size=sizeof(verify);
    if (err==ESP_OK) err=nvs_get_blob(nvs,"profile",verify,&size);
    nvs_close(nvs);
    return err==ESP_OK && size==sizeof(verify) && memcmp(data,verify,size)==0;
}
