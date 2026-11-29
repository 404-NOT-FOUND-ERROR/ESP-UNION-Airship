// SPDX-License-Identifier: Apache-2.0
#include "app_motor_control.h"
#include "app_motor_control_inbox.h"

#include <stdlib.h>

#include "app_motor_control_core.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"

#define CONTROL_TASK_STACK_BYTES 3072U
#define CONTROL_TASK_PRIORITY 8U
#define CONTROL_PERIOD_MS 10U
#define CONTROL_STOP_TIMEOUT_MS 1000U
#define OBSERVER_TASK_STACK_BYTES 4096U
#define OBSERVER_TASK_PRIORITY 1U
#define OBSERVER_PERIOD_MS 100U

/* Only the diagnostic task touches these formatting/last-seen buffers. */
typedef struct {
    app_motor_motion_snapshot_t motion, stopped;
    app_motor_control_manual_snapshot_t manual, last_manual;
    app_motor_control_bench_snapshot_t bench, last_bench;
    app_imu_snapshot_t imu;
    uint32_t stop_sequence, logged_stop_sequence;
    uint64_t next_motion_us, next_timing_us;
} control_observer_t;

struct app_motor_control {
    app_motor_control_core_t core;
    app_motor_motion_sensor_t sensor;
    app_motor_motion_snapshot_t published_motion;
    app_motor_control_request_t request;
    app_motor_control_inbox_t inbox;
    SemaphoreHandle_t finished_signal;
    SemaphoreHandle_t lifecycle_lock;
    SemaphoreHandle_t observer_finished;
    TaskHandle_t observer_task;
    portMUX_TYPE snapshot_lock;
    app_motor_safety_snapshot_t published;
    app_motor_control_bench_snapshot_t published_bench;
    app_motor_control_manual_snapshot_t published_manual;
    uint64_t timing_last_us, timing_loop_max_us;
    uint32_t timing_attitude_max_us;
    app_motor_motion_snapshot_t last_stopped;
    uint32_t stop_sequence;
    app_imu_snapshot_t published_imu;
    control_observer_t observer;
    bool observer_stop;
    bool stop_requested;
};

static uint32_t control_now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static bool should_stop(struct app_motor_control *state)
{
    (void)xSemaphoreTake(state->lifecycle_lock, portMAX_DELAY);
    const bool stop = state->stop_requested;
    (void)xSemaphoreGive(state->lifecycle_lock);
    return stop;
}

static void publish_snapshot(struct app_motor_control *state)
{
    const app_motor_motion_snapshot_t *motion=&state->core.motion.view;
    const uint64_t now_us=(uint64_t)esp_timer_get_time();
    const uint64_t loop_us = state->timing_last_us ? now_us - state->timing_last_us : 0U;
    state->timing_last_us = now_us;
    /* The 10ms owner never formats or prints. A printf lock can boost a TLS
     * owner to priority 8, starving the UI heartbeat long after the print. */
    portENTER_CRITICAL(&state->snapshot_lock);
    if (loop_us > state->timing_loop_max_us) state->timing_loop_max_us = loop_us;
    if (motion->attitude.valid && motion->attitude.age_us > state->timing_attitude_max_us)
        state->timing_attitude_max_us = motion->attitude.age_us;
    if (state->published_motion.prepared && !motion->prepared) {
        state->last_stopped = *motion;
        ++state->stop_sequence;
    }
    state->published_motion = *motion;
    state->published = state->core.snapshot;
    state->published_bench = state->core.bench;
    state->published_manual = state->core.manual;
    state->published_imu = state->core.motion.sample;
    portEXIT_CRITICAL(&state->snapshot_lock);
}

static void observer_task(void *argument)
{
    struct app_motor_control *state = argument;
    control_observer_t *o = &state->observer;
    for (;;) {
        const uint64_t now_us = (uint64_t)esp_timer_get_time();
        const bool timing_due = now_us >= o->next_timing_us;
        uint64_t loop_max_us;
        uint32_t attitude_max_us;
        portENTER_CRITICAL(&state->snapshot_lock);
        o->motion = state->published_motion;
        o->manual = state->published_manual;
        o->bench = state->published_bench;
        o->imu = state->published_imu;
        o->stopped = state->last_stopped;
        o->stop_sequence = state->stop_sequence;
        loop_max_us = state->timing_loop_max_us;
        attitude_max_us = state->timing_attitude_max_us;
        if (timing_due) {
            state->timing_loop_max_us = 0U;
            state->timing_attitude_max_us = 0U;
        }
        const bool stop = state->observer_stop;
        portEXIT_CRITICAL(&state->snapshot_lock);
        const app_motor_motion_snapshot_t *motion = &o->motion;
        if (timing_due) {
            ESP_LOGI("airboat_flight", "timing: loop_max_us=%lu attitude_age_max_us=%lu prepared=%u",
                (unsigned long)loop_max_us, (unsigned long)attitude_max_us, motion->prepared);
            o->next_timing_us = now_us + 10000000U;
        }
        if (o->stop_sequence != o->logged_stop_sequence) {
            const app_motor_motion_snapshot_t *s = &o->stopped;
            ESP_LOGW("airboat_flight","automatic stopped: reason=%u heartbeat_us=%lu attitude_state=%u age_us=%lu epoch=%lu stops=%lu",
                (unsigned)s->stop_reason,(unsigned long)s->stop_heartbeat_age_us,
                (unsigned)s->attitude.state,(unsigned long)s->attitude.age_us,
                (unsigned long)s->attitude.epoch,(unsigned long)o->stop_sequence);
            o->logged_stop_sequence = o->stop_sequence;
        }
        if (now_us>=o->next_motion_us) {
            ESP_LOGI("airboat_flight","F0 valid=%u epoch=%lu age_us=%lu rpy_deg=%.2f,%.2f,%.2f yaw_dps=%.2f prepared=%u state=%u yaw_output=%.1f",
                motion->attitude.valid,(unsigned long)motion->attitude.epoch,(unsigned long)motion->attitude.age_us,
                (double)motion->attitude.roll_deg,(double)motion->attitude.pitch_deg,(double)motion->attitude.yaw_deg,
                (double)motion->attitude.yaw_rate_dps,motion->prepared,(unsigned)motion->arbitration.state,
                (double)motion->correction.yaw_permille);
            const app_imu_snapshot_t *imu = &o->imu;
            ESP_LOGI("app_imu", "IMU n=%lu t_us=%llu state=%u valid=%u a_g=%.4f,%.4f,%.4f w_dps=%.3f,%.3f,%.3f errors=%lu err=%ld",
                (unsigned long)imu->sample_count, (unsigned long long)imu->timestamp_us,
                (unsigned)imu->state, imu->valid, (double)imu->accel_g[0],
                (double)imu->accel_g[1], (double)imu->accel_g[2],
                (double)imu->gyro_dps[0], (double)imu->gyro_dps[1], (double)imu->gyro_dps[2],
                (unsigned long)imu->error_count, (long)imu->last_error);
            o->next_motion_us=now_us+1000000U;
        }
        const app_motor_control_manual_snapshot_t *m = &o->manual;
        if (m->mode != o->last_manual.mode || m->enabled != o->last_manual.enabled ||
            m->moving != o->last_manual.moving || m->fault != o->last_manual.fault ||
            m->timed_out != o->last_manual.timed_out) {
            ESP_LOGI("airboat_motor", "mode=%u ready=%d moving=%d fault=%d timeout=%d epoch=%lu M1=%u/%u M2=%u/%u M3=%u/%u",
                (unsigned)m->mode,m->enabled,m->moving,m->fault,m->timed_out,(unsigned long)m->epoch,
                m->applied_motor[0].input_a_permille,m->applied_motor[0].input_b_permille,
                m->applied_motor[1].input_a_permille,m->applied_motor[1].input_b_permille,
                m->applied_motor[2].input_a_permille,m->applied_motor[2].input_b_permille);
        }
        const app_motor_control_bench_snapshot_t *b = &o->bench;
        if (b->enabled != o->last_bench.enabled ||
            b->pulse_active != o->last_bench.pulse_active ||
            b->fault != o->last_bench.fault ||
            b->selected_axis != o->last_bench.selected_axis) {
            ESP_LOGI("airboat_motor", "bench selection=%u enabled=%d pulse=%d fault=%d duty=%d M1=%u/%u M2=%u/%u M3=%u/%u completed=%lu",
                b->selected_axis + 1U,b->enabled,b->pulse_active,b->fault,b->pulse_permille,
                b->applied_motor[0].input_a_permille,b->applied_motor[0].input_b_permille,
                b->applied_motor[1].input_a_permille,b->applied_motor[1].input_b_permille,
                b->applied_motor[2].input_a_permille,b->applied_motor[2].input_b_permille,
                (unsigned long)b->completed_pulses);
        }
        o->last_manual = o->manual;
        o->last_bench = o->bench;
        if (stop) break;
        vTaskDelay(pdMS_TO_TICKS(OBSERVER_PERIOD_MS));
    }
    xSemaphoreGive(state->observer_finished);
    vTaskDelete(NULL);
}

static uint64_t control_now_us(void) { return (uint64_t)esp_timer_get_time(); }

static void sample_motion(struct app_motor_control *state)
{
    (void)xSemaphoreTake(state->lifecycle_lock,portMAX_DELAY);
    const app_motor_motion_sensor_t sensor=state->sensor;
    (void)xSemaphoreGive(state->lifecycle_lock);
    state->core.motion.sample.valid=false;
    if (sensor.read && !sensor.read(sensor.context,&state->core.motion.sample))
        state->core.motion.sample.valid=false;
    state->core.motion.view.environment=(app_motor_environment_t){0};
    if (sensor.read_environment && !sensor.read_environment(sensor.context,&state->core.motion.view.environment))
        state->core.motion.view.environment.head_blocked=true;
    motor_motion_sample(&state->core,sensor.read ? &state->core.motion.sample : NULL,control_now_us());
}

static bool take_next_request(struct app_motor_control *state,
                              app_motor_control_request_t *request, bool *priority)
{
    (void)xSemaphoreTake(state->lifecycle_lock, portMAX_DELAY);
    const bool found = app_motor_control_inbox_take_next(&state->inbox, request, priority);
    (void)xSemaphoreGive(state->lifecycle_lock);
    return found;
}

static bool take_priority_request(struct app_motor_control *state,
                                  app_motor_control_request_t *request)
{
    (void)xSemaphoreTake(state->lifecycle_lock, portMAX_DELAY);
    const bool found = app_motor_control_inbox_take_priority(&state->inbox, request);
    (void)xSemaphoreGive(state->lifecycle_lock);
    return found;
}

static void apply_request(struct app_motor_control *state,
                          const app_motor_control_request_t *request)
{
    if (request->is_motion_profile) {
        (void)motor_motion_configure(&state->core,&request->profile);
    } else if (request->is_motion_prepare) {
        if (control_now_ms()-request->received_ms < 250U)
            (void)motor_motion_prepare(&state->core,request->motion_epoch,control_now_us());
    } else if (request->is_motion_stop) {
        motor_motion_stop(&state->core,request->motion_epoch);
    } else if (request->is_motion) {
        (void)motor_motion_submit(&state->core,&request->motion_command,control_now_us());
    } else if (request->is_mapping) {
        (void)app_motor_control_core_configure(&state->core, &request->mapping);
    } else if (request->is_manual) {
        (void)app_motor_control_core_manual_submit(&state->core, &request->manual,
            request->received_ms, control_now_ms());
    } else if (request->is_pulse) {
        (void)app_motor_control_core_pulse_axis(&state->core, request->axis, request->pulse_permille,
            request->received_ms, control_now_ms());
    } else if (!request->is_command) {
        (void)app_motor_control_core_apply(&state->core, request->action);
    } else if (control_now_ms() - request->received_ms >=
               APP_MOTOR_SAFETY_COMMAND_TIMEOUT_MS) {
        (void)app_motor_control_core_apply(&state->core, APP_MOTOR_CONTROL_ACTION_DISARM);
    } else {
        (void)app_motor_control_core_submit(&state->core, &request->command,
                                            request->received_ms);
    }
}

static void control_task(void *argument)
{
    struct app_motor_control *state = argument;
    TickType_t last_wake = xTaskGetTickCount();
    const TickType_t period = pdMS_TO_TICKS(CONTROL_PERIOD_MS) > 0 ?
                              pdMS_TO_TICKS(CONTROL_PERIOD_MS) : 1;
    for (;;) {
        if (should_stop(state)) {
            (void)app_motor_control_core_apply(&state->core, APP_MOTOR_CONTROL_ACTION_DISARM);
            (void)app_motor_control_core_tick(&state->core, control_now_ms());
            publish_snapshot(state);
            break;
        }
        app_motor_control_request_t *request=&state->request;
        sample_motion(state);
        bool priority;
        size_t processed = 0;
        while (processed < APP_MOTOR_CONTROL_QUEUE_CAPACITY &&
               take_next_request(state, request, &priority)) {
            apply_request(state, request);
            ++processed;
            if (priority) {
                break;
            }
        }
        if (take_priority_request(state, request)) {
            apply_request(state, request);
        }
        motor_motion_tick(&state->core,control_now_us());
        (void)app_motor_control_core_tick(&state->core, control_now_ms());
        publish_snapshot(state);
        vTaskDelayUntil(&last_wake, period);
    }
    portENTER_CRITICAL(&state->snapshot_lock);
    state->observer_stop = true;
    portEXIT_CRITICAL(&state->snapshot_lock);
    xSemaphoreGive(state->finished_signal);
    vTaskDelete(NULL);
}

app_motor_control_result_t app_motor_control_create(app_motor_control_handle_t *out_handle)
{
    if (!out_handle) {
        return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    }
    *out_handle = NULL;
    struct app_motor_control *state = calloc(1, sizeof(*state));
    if (!state) {
        return APP_MOTOR_CONTROL_NO_MEMORY;
    }
    state->snapshot_lock = (portMUX_TYPE)portMUX_INITIALIZER_UNLOCKED;
    state->lifecycle_lock = xSemaphoreCreateMutex();
    state->finished_signal = xSemaphoreCreateBinary();
    state->observer_finished = xSemaphoreCreateBinary();
    app_motor_control_inbox_init(&state->inbox);
    if (!state->lifecycle_lock || !state->finished_signal || !state->observer_finished ||
        app_motor_control_core_init(&state->core, control_now_ms()) != APP_MOTOR_CONTROL_OK) {
        if (state->finished_signal) vSemaphoreDelete(state->finished_signal);
        if (state->observer_finished) vSemaphoreDelete(state->observer_finished);
        if (state->lifecycle_lock) vSemaphoreDelete(state->lifecycle_lock);
        free(state);
        return APP_MOTOR_CONTROL_NO_MEMORY;
    }
    state->published = state->core.snapshot;
    state->published_bench = state->core.bench;
    state->published_manual = state->core.manual;
    if (xTaskCreate(control_task, "airboat_motor", CONTROL_TASK_STACK_BYTES, state,
                    CONTROL_TASK_PRIORITY, NULL) != pdPASS) {
        app_motor_control_core_deinit(&state->core);
        vSemaphoreDelete(state->finished_signal);
        vSemaphoreDelete(state->observer_finished);
        vSemaphoreDelete(state->lifecycle_lock);
        free(state);
        return APP_MOTOR_CONTROL_NO_MEMORY;
    }
    if (xTaskCreate(observer_task, "airboat_diag", OBSERVER_TASK_STACK_BYTES, state,
                    OBSERVER_TASK_PRIORITY, &state->observer_task) != pdPASS) {
        state->observer_task = NULL;
        /* Diagnostics are optional; the control owner remains available. */
        ESP_LOGW("airboat_motor", "diagnostic observer unavailable");
    }
    *out_handle = state;
    return APP_MOTOR_CONTROL_OK;
}

app_motor_control_result_t app_motor_control_post(
    app_motor_control_handle_t handle, app_motor_control_action_t action)
{
    if (!handle || action < APP_MOTOR_CONTROL_ACTION_ARM ||
        action > APP_MOTOR_CONTROL_ACTION_REMOTE_RELEASE) {
        return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    }
    (void)xSemaphoreTake(handle->lifecycle_lock, portMAX_DELAY);
    if (handle->stop_requested) {
        (void)xSemaphoreGive(handle->lifecycle_lock);
        return APP_MOTOR_CONTROL_INVALID_STATE;
    }
    const app_motor_control_result_t result =
        app_motor_control_inbox_post(&handle->inbox, action);
    (void)xSemaphoreGive(handle->lifecycle_lock);
    return result;
}

app_motor_control_result_t app_motor_control_submit(
    app_motor_control_handle_t handle, const app_motor_safety_command_t *command)
{
    if (!handle || !command) {
        return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    }
    (void)xSemaphoreTake(handle->lifecycle_lock, portMAX_DELAY);
    if (handle->stop_requested) {
        (void)xSemaphoreGive(handle->lifecycle_lock);
        return APP_MOTOR_CONTROL_INVALID_STATE;
    }
    const app_motor_control_result_t result = app_motor_control_inbox_submit(
        &handle->inbox, command, control_now_ms());
    (void)xSemaphoreGive(handle->lifecycle_lock);
    return result;
}

app_motor_control_result_t app_motor_control_read(
    app_motor_control_handle_t handle, app_motor_safety_snapshot_t *out_snapshot)
{
    if (!handle || !out_snapshot) {
        return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    }
    portENTER_CRITICAL(&handle->snapshot_lock);
    *out_snapshot = handle->published;
    portEXIT_CRITICAL(&handle->snapshot_lock);
    return APP_MOTOR_CONTROL_OK;
}

app_motor_control_result_t app_motor_control_bench_pulse(
    app_motor_control_handle_t handle, int16_t signed_permille)
{
    return app_motor_control_bench_pulse_axis(handle, 0U, signed_permille);
}

app_motor_control_result_t app_motor_control_bench_pulse_axis(
    app_motor_control_handle_t handle, uint8_t axis, int16_t signed_permille)
{
    if (!handle) return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    (void)xSemaphoreTake(handle->lifecycle_lock, portMAX_DELAY);
    const app_motor_control_result_t result = handle->stop_requested ?
        APP_MOTOR_CONTROL_INVALID_STATE : app_motor_control_inbox_pulse_axis(
            &handle->inbox, axis, signed_permille, control_now_ms());
    (void)xSemaphoreGive(handle->lifecycle_lock);
    return result;
}

app_motor_control_result_t app_motor_control_read_bench(
    app_motor_control_handle_t handle, app_motor_control_bench_snapshot_t *out)
{
    if (!handle || !out) return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    portENTER_CRITICAL(&handle->snapshot_lock);
    *out = handle->published_bench;
    portEXIT_CRITICAL(&handle->snapshot_lock);
    return APP_MOTOR_CONTROL_OK;
}

app_motor_control_result_t app_motor_control_destroy(app_motor_control_handle_t *handle)
{
    if (!handle) return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    struct app_motor_control *state = *handle;
    if (!state) return APP_MOTOR_CONTROL_OK;
    (void)xSemaphoreTake(state->lifecycle_lock, portMAX_DELAY);
    state->stop_requested = true;
    app_motor_control_inbox_clear(&state->inbox);
    (void)xSemaphoreGive(state->lifecycle_lock);
    if (xSemaphoreTake(state->finished_signal,
                       pdMS_TO_TICKS(CONTROL_STOP_TIMEOUT_MS)) != pdTRUE) {
        return APP_MOTOR_CONTROL_TIMEOUT;
    }
    /* Preserve completion for a retry if a slow print delays observer exit. */
    xSemaphoreGive(state->finished_signal);
    if (state->observer_task && xSemaphoreTake(state->observer_finished,
            pdMS_TO_TICKS(CONTROL_STOP_TIMEOUT_MS)) != pdTRUE)
        return APP_MOTOR_CONTROL_TIMEOUT;
    vSemaphoreDelete(state->observer_finished);
    vSemaphoreDelete(state->finished_signal);
    vSemaphoreDelete(state->lifecycle_lock);
    app_motor_control_core_deinit(&state->core);
    free(state);
    *handle = NULL;
    return APP_MOTOR_CONTROL_OK;
}

app_motor_control_result_t app_motor_control_manual_submit(app_motor_control_handle_t handle,
    const app_motor_control_manual_command_t *command)
{
    if (!handle || !command) return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    (void)xSemaphoreTake(handle->lifecycle_lock, portMAX_DELAY);
    const app_motor_control_result_t result = handle->stop_requested ?
        APP_MOTOR_CONTROL_INVALID_STATE : app_motor_control_inbox_manual(&handle->inbox, command, control_now_ms());
    (void)xSemaphoreGive(handle->lifecycle_lock);
    return result;
}

app_motor_control_result_t app_motor_control_manual_configure(app_motor_control_handle_t handle,
    const app_motor_control_mapping_t *mapping)
{
    if (!handle || !mapping) return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    (void)xSemaphoreTake(handle->lifecycle_lock, portMAX_DELAY);
    const app_motor_control_result_t result = handle->stop_requested ?
        APP_MOTOR_CONTROL_INVALID_STATE : app_motor_control_inbox_configure(&handle->inbox, mapping);
    (void)xSemaphoreGive(handle->lifecycle_lock);
    return result;
}

app_motor_control_result_t app_motor_control_read_manual(app_motor_control_handle_t handle,
    app_motor_control_manual_snapshot_t *out)
{
    if (!handle || !out) return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    portENTER_CRITICAL(&handle->snapshot_lock);
    *out = handle->published_manual;
    portEXIT_CRITICAL(&handle->snapshot_lock);
    return APP_MOTOR_CONTROL_OK;
}

app_motor_control_result_t app_motor_motion_bind_sensor(app_motor_control_handle_t handle,
    const app_motor_motion_sensor_t *sensor)
{
    if (!handle || !sensor || !sensor->read) return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    (void)xSemaphoreTake(handle->lifecycle_lock,portMAX_DELAY);
    const bool accepted=!handle->stop_requested && !handle->sensor.read;
    if (accepted) handle->sensor=*sensor;
    (void)xSemaphoreGive(handle->lifecycle_lock);
    return accepted ? APP_MOTOR_CONTROL_OK : APP_MOTOR_CONTROL_INVALID_STATE;
}

app_motor_control_result_t app_motor_motion_read(app_motor_control_handle_t handle,
    app_motor_motion_snapshot_t *out)
{
    if (!handle || !out) return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    portENTER_CRITICAL(&handle->snapshot_lock);
    *out=handle->published_motion;
    portEXIT_CRITICAL(&handle->snapshot_lock);
    return APP_MOTOR_CONTROL_OK;
}

app_motor_control_result_t app_motor_motion_configure(app_motor_control_handle_t handle,
    const app_motion_profile_t *profile)
{
    if (!handle || !app_motion_profile_valid(profile)) return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    (void)xSemaphoreTake(handle->lifecycle_lock,portMAX_DELAY);
    const app_motor_control_result_t result=handle->stop_requested ? APP_MOTOR_CONTROL_INVALID_STATE :
        app_motor_control_inbox_post(&handle->inbox,APP_MOTOR_CONTROL_ACTION_DISARM);
    if (result==APP_MOTOR_CONTROL_OK && handle->inbox.priority_action!=APP_MOTOR_CONTROL_ACTION_ESTOP) {
        handle->inbox.motion_profile_pending=true;
        handle->inbox.latest_motion.profile=*profile;
    }
    (void)xSemaphoreGive(handle->lifecycle_lock);
    return result;
}

app_motor_control_result_t app_motor_motion_prepare(app_motor_control_handle_t handle, uint32_t epoch)
{
    if (!handle || !epoch) return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    (void)xSemaphoreTake(handle->lifecycle_lock,portMAX_DELAY);
    app_motor_control_result_t result=APP_MOTOR_CONTROL_INVALID_STATE;
    if (!handle->stop_requested && !handle->inbox.priority_pending &&
        handle->inbox.count<APP_MOTOR_CONTROL_QUEUE_CAPACITY) {
        const size_t slot=(handle->inbox.head+handle->inbox.count)%APP_MOTOR_CONTROL_QUEUE_CAPACITY;
        handle->inbox.requests[slot]=(app_motor_control_request_t){.is_motion_prepare=true,
            .motion_epoch=epoch,.received_ms=control_now_ms()};
        ++handle->inbox.count; result=APP_MOTOR_CONTROL_OK;
    }
    (void)xSemaphoreGive(handle->lifecycle_lock);
    return result;
}

app_motor_control_result_t app_motor_motion_stop(app_motor_control_handle_t handle, uint32_t epoch)
{
    if (!handle) return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    (void)xSemaphoreTake(handle->lifecycle_lock,portMAX_DELAY);
    if (!handle->stop_requested) {
        handle->inbox.motion_stop_epoch=epoch;
        handle->inbox.motion_stop_pending=true;
        handle->inbox.motion_pending=false;
    }
    const bool closing=handle->stop_requested;
    (void)xSemaphoreGive(handle->lifecycle_lock);
    return closing ? APP_MOTOR_CONTROL_INVALID_STATE : APP_MOTOR_CONTROL_OK;
}

app_motor_control_result_t app_motor_motion_submit(app_motor_control_handle_t handle,
    const app_motor_motion_command_t *command)
{
    if (!handle || !command) return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    (void)xSemaphoreTake(handle->lifecycle_lock,portMAX_DELAY);
    const bool accepted=!handle->stop_requested && !handle->inbox.priority_pending &&
        !handle->inbox.motion_stop_pending;
    if (accepted) {
        handle->inbox.latest_motion=(app_motor_control_request_t){.is_motion=true,.motion_command=*command};
        handle->inbox.motion_pending=true;
    }
    (void)xSemaphoreGive(handle->lifecycle_lock);
    return accepted ? APP_MOTOR_CONTROL_OK : APP_MOTOR_CONTROL_INVALID_STATE;
}
