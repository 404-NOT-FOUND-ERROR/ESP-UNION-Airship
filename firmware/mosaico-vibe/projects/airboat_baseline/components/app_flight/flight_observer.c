// SPDX-License-Identifier: Apache-2.0
#include "app_flight_observer.h"
#include <inttypes.h>
#include <stdlib.h>
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define FLIGHT_OBSERVER_STACK_BYTES 4096U
#define FLIGHT_OBSERVER_PRIORITY 3U
#define FLIGHT_OBSERVER_LOG_US 1000000U
#define FLIGHT_OBSERVER_STOP_MAX_MS 1000U

struct app_flight_observer {
    app_imu_handle_t imu; // Borrowed; app_imu remains the hardware owner.
    app_flight_handle_t estimator;
    portMUX_TYPE lock;
    SemaphoreHandle_t finished_signal;
    bool stop_requested, finished;
    app_imu_snapshot_t input;
    app_flight_snapshot_t working, published;
};

static void observer_task(void *argument)
{
    struct app_flight_observer *o=argument;
    uint64_t next_log_us=0;
    for (;;) {
        portENTER_CRITICAL(&o->lock);
        const bool stopping=o->stop_requested;
        portEXIT_CRITICAL(&o->lock);
        if (stopping) break;
        const esp_err_t error=app_imu_read(o->imu,&o->input);
        /* Read time follows the snapshot so a just-published sample is not future-dated. */
        const uint64_t now_us=(uint64_t)esp_timer_get_time();
        if (error != ESP_OK) o->input.valid=false;
        (void)app_flight_update(o->estimator,&o->input,now_us);
        (void)app_flight_read(o->estimator,now_us,&o->working);
        portENTER_CRITICAL(&o->lock);
        o->published=o->working;
        portEXIT_CRITICAL(&o->lock);
        if (now_us >= next_log_us) {
            ESP_LOGI("airboat_flight", "F0 state=%u valid=%u epoch=%" PRIu32
                     " t_us=%" PRIu64 " age_us=%" PRIu32 " dt_ms=%.2f"
                     " rpy_deg=%.2f,%.2f,%.2f yaw_dps=%.2f gravity=%u preview_only=1",
                     (unsigned)o->working.state,(unsigned)o->working.valid,o->working.epoch,
                     o->working.timestamp_us,o->working.age_us,(double)(o->working.dt_s*1000.0f),
                     (double)o->working.roll_deg,(double)o->working.pitch_deg,
                     (double)o->working.yaw_deg,(double)o->working.yaw_rate_dps,
                     (unsigned)o->working.gravity_used);
            next_log_us=now_us+FLIGHT_OBSERVER_LOG_US;
        }
        vTaskDelay(pdMS_TO_TICKS(APP_IMU_PERIOD_MS));
    }
    app_flight_destroy(&o->estimator);
    portENTER_CRITICAL(&o->lock);
    o->published.valid=false;
    o->published.state=APP_FLIGHT_WAITING;
    o->finished=true;
    portEXIT_CRITICAL(&o->lock);
    xSemaphoreGive(o->finished_signal);
    vTaskDelete(NULL);
}

esp_err_t app_flight_observer_start(app_imu_handle_t imu, app_flight_observer_handle_t *out)
{
    if (!out) return ESP_ERR_INVALID_ARG;
    *out=NULL;
    if (!imu) return ESP_ERR_INVALID_ARG;
    struct app_flight_observer *o=calloc(1,sizeof(*o));
    if (!o) return ESP_ERR_NO_MEM;
    app_flight_config_t config;
    app_flight_default_config(&config);
    o->imu=imu;
    o->lock=(portMUX_TYPE)portMUX_INITIALIZER_UNLOCKED;
    o->finished_signal=xSemaphoreCreateBinary();
    if (o->finished_signal && app_flight_create(&config,&o->estimator) &&
        xTaskCreate(observer_task,"airboat_flight",FLIGHT_OBSERVER_STACK_BYTES,o,
                    FLIGHT_OBSERVER_PRIORITY,NULL) == pdPASS) {
        *out=o;
        return ESP_OK;
    }
    app_flight_destroy(&o->estimator);
    if (o->finished_signal) vSemaphoreDelete(o->finished_signal);
    free(o);
    return ESP_ERR_NO_MEM;
}

esp_err_t app_flight_observer_read(app_flight_observer_handle_t o, app_flight_snapshot_t *out)
{
    if (!o || !out) return ESP_ERR_INVALID_ARG;
    portENTER_CRITICAL(&o->lock);
    *out=o->published;
    const uint64_t now_us=(uint64_t)esp_timer_get_time();
    portEXIT_CRITICAL(&o->lock);
    const uint64_t age=now_us >= out->timestamp_us ? now_us-out->timestamp_us : UINT64_MAX;
    out->age_us=age > UINT32_MAX ? UINT32_MAX : (uint32_t)age;
    if (out->valid && age > APP_IMU_STALE_MS*1000U) {
        out->valid=out->heading_valid=false;
        out->state=APP_FLIGHT_STALE;
    }
    return ESP_OK;
}

esp_err_t app_flight_observer_stop(app_flight_observer_handle_t o, uint32_t timeout_ms)
{
    if (!o || timeout_ms > FLIGHT_OBSERVER_STOP_MAX_MS) return ESP_ERR_INVALID_ARG;
    portENTER_CRITICAL(&o->lock);
    o->stop_requested=true;
    const bool finished=o->finished;
    portEXIT_CRITICAL(&o->lock);
    if (!finished && xSemaphoreTake(o->finished_signal,pdMS_TO_TICKS(timeout_ms)) != pdTRUE)
        return ESP_ERR_TIMEOUT;
    /* Like app_imu, the publication context/semaphore lives until reboot;
     * no cross-core give/delete race, reads remain well-defined after stop. */
    return ESP_OK;
}
