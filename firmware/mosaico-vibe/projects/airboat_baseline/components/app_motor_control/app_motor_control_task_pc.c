// SPDX-License-Identifier: Apache-2.0
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <stdlib.h>

#include "app_motor_control.h"
#include "app_motor_control_core.h"
#include "app_motor_control_inbox.h"

#define CONTROL_PERIOD_MS 10U
#define CONTROL_STOP_TIMEOUT_MS 1000U

struct app_motor_control {
    app_motor_control_core_t core;
    app_motor_motion_sensor_t sensor;
    app_motor_motion_snapshot_t published_motion;
    app_motor_control_request_t request;
    SRWLOCK lock;
    CONDITION_VARIABLE wake;
    HANDLE task;
    app_motor_control_inbox_t inbox;
    app_motor_safety_snapshot_t published;
    app_motor_control_bench_snapshot_t published_bench;
    app_motor_control_manual_snapshot_t published_manual;
    bool stop_requested;
};

static uint32_t control_now_ms(void)
{
    return (uint32_t)GetTickCount64();
}

static uint64_t control_now_us(void) { return (uint64_t)GetTickCount64()*1000U; }

static void sample_motion(struct app_motor_control *state)
{
    AcquireSRWLockExclusive(&state->lock);
    const app_motor_motion_sensor_t sensor=state->sensor;
    ReleaseSRWLockExclusive(&state->lock);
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
    bool found = false;
    AcquireSRWLockExclusive(&state->lock);
    found = app_motor_control_inbox_take_next(&state->inbox, request, priority);
    ReleaseSRWLockExclusive(&state->lock);
    return found;
}

static bool take_priority_request(struct app_motor_control *state,
                                  app_motor_control_request_t *request)
{
    AcquireSRWLockExclusive(&state->lock);
    const bool found = app_motor_control_inbox_take_priority(&state->inbox, request);
    ReleaseSRWLockExclusive(&state->lock);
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

static DWORD WINAPI control_task(void *argument)
{
    struct app_motor_control *state = argument;
    for (;;) {
        AcquireSRWLockExclusive(&state->lock);
        const ULONGLONG deadline = GetTickCount64() + CONTROL_PERIOD_MS;
        while (!state->stop_requested) {
            const ULONGLONG now = GetTickCount64();
            if (now >= deadline) {
                break;
            }
            const DWORD remaining = (DWORD)(deadline - now);
            if (!SleepConditionVariableSRW(&state->wake, &state->lock, remaining, 0) &&
                GetLastError() == ERROR_TIMEOUT) {
                break;
            }
        }
        const bool stop = state->stop_requested;
        ReleaseSRWLockExclusive(&state->lock);

        if (stop) {
            (void)app_motor_control_core_apply(&state->core, APP_MOTOR_CONTROL_ACTION_DISARM);
            (void)app_motor_control_core_tick(&state->core, control_now_ms());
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
        if (!stop && take_priority_request(state, request)) {
            apply_request(state, request);
        }
        motor_motion_tick(&state->core,control_now_us());
        (void)app_motor_control_core_tick(&state->core, control_now_ms());

        AcquireSRWLockExclusive(&state->lock);
        state->published_motion=state->core.motion.view;
        state->published = state->core.snapshot;
        state->published_bench = state->core.bench;
        state->published_manual = state->core.manual;
        ReleaseSRWLockExclusive(&state->lock);
    }
    AcquireSRWLockExclusive(&state->lock);
    state->published = state->core.snapshot;
    state->published_bench = state->core.bench;
    state->published_manual = state->core.manual;
    ReleaseSRWLockExclusive(&state->lock);
    return 0;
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
    InitializeSRWLock(&state->lock);
    InitializeConditionVariable(&state->wake);
    app_motor_control_inbox_init(&state->inbox);
    const app_motor_control_result_t initialized =
        app_motor_control_core_init(&state->core, control_now_ms());
    if (initialized != APP_MOTOR_CONTROL_OK) {
        free(state);
        return initialized;
    }
    state->published = state->core.snapshot;
    state->published_bench = state->core.bench;
    state->published_manual = state->core.manual;
    state->task = CreateThread(NULL, 0, control_task, state, 0, NULL);
    if (!state->task) {
        app_motor_control_core_deinit(&state->core);
        free(state);
        return APP_MOTOR_CONTROL_NO_MEMORY;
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
    AcquireSRWLockExclusive(&handle->lock);
    if (handle->stop_requested) {
        ReleaseSRWLockExclusive(&handle->lock);
        return APP_MOTOR_CONTROL_INVALID_STATE;
    }
    const app_motor_control_result_t result =
        app_motor_control_inbox_post(&handle->inbox, action);
    if (result == APP_MOTOR_CONTROL_OK) {
        WakeConditionVariable(&handle->wake);
    }
    ReleaseSRWLockExclusive(&handle->lock);
    return result;
}

app_motor_control_result_t app_motor_control_submit(
    app_motor_control_handle_t handle, const app_motor_safety_command_t *command)
{
    if (!handle || !command) {
        return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    }
    AcquireSRWLockExclusive(&handle->lock);
    if (handle->stop_requested) {
        ReleaseSRWLockExclusive(&handle->lock);
        return APP_MOTOR_CONTROL_INVALID_STATE;
    }
    const app_motor_control_result_t result = app_motor_control_inbox_submit(
        &handle->inbox, command, control_now_ms());
    if (result == APP_MOTOR_CONTROL_OK) WakeConditionVariable(&handle->wake);
    ReleaseSRWLockExclusive(&handle->lock);
    return result;
}

app_motor_control_result_t app_motor_control_read(
    app_motor_control_handle_t handle, app_motor_safety_snapshot_t *out_snapshot)
{
    if (!handle || !out_snapshot) {
        return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    }
    AcquireSRWLockShared(&handle->lock);
    *out_snapshot = handle->published;
    ReleaseSRWLockShared(&handle->lock);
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
    AcquireSRWLockExclusive(&handle->lock);
    const app_motor_control_result_t result = handle->stop_requested ?
        APP_MOTOR_CONTROL_INVALID_STATE : app_motor_control_inbox_pulse_axis(
            &handle->inbox, axis, signed_permille, control_now_ms());
    ReleaseSRWLockExclusive(&handle->lock);
    return result;
}

app_motor_control_result_t app_motor_control_read_bench(
    app_motor_control_handle_t handle, app_motor_control_bench_snapshot_t *out)
{
    if (!handle || !out) return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    AcquireSRWLockShared(&handle->lock);
    *out = handle->published_bench;
    ReleaseSRWLockShared(&handle->lock);
    return APP_MOTOR_CONTROL_OK;
}

app_motor_control_result_t app_motor_control_destroy(app_motor_control_handle_t *handle)
{
    if (!handle) {
        return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    }
    struct app_motor_control *state = *handle;
    if (!state) {
        return APP_MOTOR_CONTROL_OK;
    }
    AcquireSRWLockExclusive(&state->lock);
    state->stop_requested = true;
    app_motor_control_inbox_clear(&state->inbox);
    WakeAllConditionVariable(&state->wake);
    ReleaseSRWLockExclusive(&state->lock);
    if (WaitForSingleObject(state->task, CONTROL_STOP_TIMEOUT_MS) != WAIT_OBJECT_0) {
        return APP_MOTOR_CONTROL_TIMEOUT;
    }
    CloseHandle(state->task);
    app_motor_control_core_deinit(&state->core);
    free(state);
    *handle = NULL;
    return APP_MOTOR_CONTROL_OK;
}

app_motor_control_result_t app_motor_control_manual_submit(app_motor_control_handle_t handle,
    const app_motor_control_manual_command_t *command)
{
    if (!handle || !command) return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    AcquireSRWLockExclusive(&handle->lock);
    const app_motor_control_result_t result = handle->stop_requested ?
        APP_MOTOR_CONTROL_INVALID_STATE : app_motor_control_inbox_manual(&handle->inbox, command, control_now_ms());
    ReleaseSRWLockExclusive(&handle->lock);
    return result;
}

app_motor_control_result_t app_motor_control_manual_configure(app_motor_control_handle_t handle,
    const app_motor_control_mapping_t *mapping)
{
    if (!handle || !mapping) return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    AcquireSRWLockExclusive(&handle->lock);
    const app_motor_control_result_t result = handle->stop_requested ?
        APP_MOTOR_CONTROL_INVALID_STATE : app_motor_control_inbox_configure(&handle->inbox, mapping);
    ReleaseSRWLockExclusive(&handle->lock);
    return result;
}

app_motor_control_result_t app_motor_control_read_manual(app_motor_control_handle_t handle,
    app_motor_control_manual_snapshot_t *out)
{
    if (!handle || !out) return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    AcquireSRWLockExclusive(&handle->lock);
    *out = handle->published_manual;
    ReleaseSRWLockExclusive(&handle->lock);
    return APP_MOTOR_CONTROL_OK;
}

app_motor_control_result_t app_motor_motion_bind_sensor(app_motor_control_handle_t handle,
    const app_motor_motion_sensor_t *sensor)
{
    if (!handle || !sensor || !sensor->read) return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    AcquireSRWLockExclusive(&handle->lock);
    const bool accepted=!handle->stop_requested && !handle->sensor.read;
    if (accepted) handle->sensor=*sensor;
    ReleaseSRWLockExclusive(&handle->lock);
    return accepted ? APP_MOTOR_CONTROL_OK : APP_MOTOR_CONTROL_INVALID_STATE;
}

app_motor_control_result_t app_motor_motion_read(app_motor_control_handle_t handle,
    app_motor_motion_snapshot_t *out)
{
    if (!handle || !out) return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    AcquireSRWLockExclusive(&handle->lock);
    *out=handle->published_motion;
    ReleaseSRWLockExclusive(&handle->lock);
    return APP_MOTOR_CONTROL_OK;
}

app_motor_control_result_t app_motor_motion_configure(app_motor_control_handle_t handle,
    const app_motion_profile_t *profile)
{
    if (!handle || !app_motion_profile_valid(profile)) return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    AcquireSRWLockExclusive(&handle->lock);
    const app_motor_control_result_t result=handle->stop_requested ? APP_MOTOR_CONTROL_INVALID_STATE :
        app_motor_control_inbox_post(&handle->inbox,APP_MOTOR_CONTROL_ACTION_DISARM);
    if (result==APP_MOTOR_CONTROL_OK && handle->inbox.priority_action!=APP_MOTOR_CONTROL_ACTION_ESTOP) {
        handle->inbox.motion_profile_pending=true;
        handle->inbox.latest_motion.profile=*profile;
    }
    ReleaseSRWLockExclusive(&handle->lock);
    return result;
}

app_motor_control_result_t app_motor_motion_prepare(app_motor_control_handle_t handle, uint32_t epoch)
{
    if (!handle || !epoch) return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    AcquireSRWLockExclusive(&handle->lock);
    app_motor_control_result_t result=APP_MOTOR_CONTROL_INVALID_STATE;
    if (!handle->stop_requested && !handle->inbox.priority_pending &&
        handle->inbox.count<APP_MOTOR_CONTROL_QUEUE_CAPACITY) {
        const size_t slot=(handle->inbox.head+handle->inbox.count)%APP_MOTOR_CONTROL_QUEUE_CAPACITY;
        handle->inbox.requests[slot]=(app_motor_control_request_t){.is_motion_prepare=true,
            .motion_epoch=epoch,.received_ms=control_now_ms()};
        ++handle->inbox.count; result=APP_MOTOR_CONTROL_OK;
    }
    ReleaseSRWLockExclusive(&handle->lock);
    return result;
}

app_motor_control_result_t app_motor_motion_stop(app_motor_control_handle_t handle, uint32_t epoch)
{
    if (!handle) return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    AcquireSRWLockExclusive(&handle->lock);
    if (!handle->stop_requested) {
        handle->inbox.motion_stop_epoch=epoch;
        handle->inbox.motion_stop_pending=true;
        handle->inbox.motion_pending=false;
    }
    const bool closing=handle->stop_requested;
    ReleaseSRWLockExclusive(&handle->lock);
    return closing ? APP_MOTOR_CONTROL_INVALID_STATE : APP_MOTOR_CONTROL_OK;
}

app_motor_control_result_t app_motor_motion_submit(app_motor_control_handle_t handle,
    const app_motor_motion_command_t *command)
{
    if (!handle || !command) return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    AcquireSRWLockExclusive(&handle->lock);
    const bool accepted=!handle->stop_requested && !handle->inbox.priority_pending &&
        !handle->inbox.motion_stop_pending;
    if (accepted) {
        handle->inbox.latest_motion=(app_motor_control_request_t){.is_motion=true,.motion_command=*command};
        handle->inbox.motion_pending=true;
    }
    ReleaseSRWLockExclusive(&handle->lock);
    return accepted ? APP_MOTOR_CONTROL_OK : APP_MOTOR_CONTROL_INVALID_STATE;
}
