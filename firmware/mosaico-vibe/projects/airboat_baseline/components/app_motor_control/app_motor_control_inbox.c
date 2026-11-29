// SPDX-License-Identifier: Apache-2.0
#include "app_motor_control_inbox.h"

#include <string.h>
#include "app_motor_control_core.h"

void app_motor_control_inbox_init(app_motor_control_inbox_t *inbox)
{
    if (inbox) {
        memset(inbox, 0, sizeof(*inbox));
    }
}

void app_motor_control_inbox_clear(app_motor_control_inbox_t *inbox)
{
    if (inbox) {
        inbox->motion_pending=false;
        inbox->motion_stop_pending=false;
        inbox->motion_profile_pending=false;
        inbox->head = 0;
        inbox->count = 0;
        inbox->priority_pending = false;
        inbox->priority_mapping = false;
        inbox->manual_pending = false;
    }
}

app_motor_control_result_t app_motor_control_inbox_post(
    app_motor_control_inbox_t *inbox, app_motor_control_action_t action)
{
    if (!inbox || action < APP_MOTOR_CONTROL_ACTION_ARM ||
        action > APP_MOTOR_CONTROL_ACTION_REMOTE_RELEASE) {
        return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    }
    const bool selection = action >= APP_MOTOR_CONTROL_ACTION_BENCH_M1 &&
        action <= APP_MOTOR_CONTROL_ACTION_BENCH_ALL;
    if (selection && inbox->priority_pending &&
        inbox->priority_action < APP_MOTOR_CONTROL_ACTION_BENCH_M1)
        return APP_MOTOR_CONTROL_INVALID_STATE;
    if ((action == APP_MOTOR_CONTROL_ACTION_MANUAL_RELEASE ||
         action == APP_MOTOR_CONTROL_ACTION_REMOTE_RELEASE) && inbox->priority_pending &&
        inbox->priority_action != action)
        return APP_MOTOR_CONTROL_INVALID_STATE;
    if (action == APP_MOTOR_CONTROL_ACTION_ESTOP ||
        action == APP_MOTOR_CONTROL_ACTION_DISARM || selection ||
        action == APP_MOTOR_CONTROL_ACTION_MANUAL_RELEASE ||
        action == APP_MOTOR_CONTROL_ACTION_REMOTE_RELEASE) {
        inbox->motion_pending=false;
        inbox->motion_profile_pending=false;
        inbox->head = 0;
        inbox->count = 0;
        inbox->manual_pending = false;
        if (!inbox->priority_pending || action == APP_MOTOR_CONTROL_ACTION_ESTOP ||
            inbox->priority_action != APP_MOTOR_CONTROL_ACTION_ESTOP) {
            inbox->priority_action = action;
            inbox->priority_mapping = false;
            inbox->priority_pending = true;
        }
        return APP_MOTOR_CONTROL_OK;
    }
    if ((action == APP_MOTOR_CONTROL_ACTION_BENCH_PREPARE ||
        action == APP_MOTOR_CONTROL_ACTION_MANUAL_PREPARE ||
        action == APP_MOTOR_CONTROL_ACTION_REMOTE_PREPARE) && inbox->priority_pending)
        return APP_MOTOR_CONTROL_INVALID_STATE;
    if (inbox->count == APP_MOTOR_CONTROL_QUEUE_CAPACITY) {
        return APP_MOTOR_CONTROL_QUEUE_FULL;
    }
    const size_t tail = (inbox->head + inbox->count) % APP_MOTOR_CONTROL_QUEUE_CAPACITY;
    inbox->requests[tail] = (app_motor_control_request_t) {.action = action};
    ++inbox->count;
    return APP_MOTOR_CONTROL_OK;
}

app_motor_control_result_t app_motor_control_inbox_pulse(
    app_motor_control_inbox_t *inbox, int16_t signed_permille, uint32_t received_ms)
{
    return app_motor_control_inbox_pulse_axis(inbox, 0U, signed_permille, received_ms);
}

app_motor_control_result_t app_motor_control_inbox_pulse_axis(
    app_motor_control_inbox_t *inbox, uint8_t axis, int16_t signed_permille, uint32_t received_ms)
{
    if (axis > APP_MOTOR_CONTROL_BENCH_ALL) return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    if (!inbox || !app_motor_control_pulse_valid(signed_permille))
        return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    if (inbox->priority_pending) return APP_MOTOR_CONTROL_INVALID_STATE;
    if (inbox->count == APP_MOTOR_CONTROL_QUEUE_CAPACITY)
        return APP_MOTOR_CONTROL_QUEUE_FULL;
    const size_t tail = (inbox->head + inbox->count) % APP_MOTOR_CONTROL_QUEUE_CAPACITY;
    inbox->requests[tail] = (app_motor_control_request_t) {
        .is_pulse = true, .axis = axis, .pulse_permille = signed_permille, .received_ms = received_ms,
    };
    ++inbox->count;
    return APP_MOTOR_CONTROL_OK;
}

app_motor_control_result_t app_motor_control_inbox_submit(
    app_motor_control_inbox_t *inbox, const app_motor_safety_command_t *command,
    uint32_t received_ms)
{
    if (!inbox || !command) {
        return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    }
    if (inbox->count == APP_MOTOR_CONTROL_QUEUE_CAPACITY) {
        return APP_MOTOR_CONTROL_QUEUE_FULL;
    }
    const size_t tail = (inbox->head + inbox->count) % APP_MOTOR_CONTROL_QUEUE_CAPACITY;
    inbox->requests[tail] = (app_motor_control_request_t) {
        .is_command = true,
        .command = *command,
        .received_ms = received_ms,
    };
    ++inbox->count;
    return APP_MOTOR_CONTROL_OK;
}

bool app_motor_control_inbox_take_priority(app_motor_control_inbox_t *inbox,
                                           app_motor_control_request_t *request)
{
    if (!inbox || !request || !inbox->priority_pending) {
        return false;
    }
    *request = (app_motor_control_request_t) {
        .action = inbox->priority_action,
        .is_mapping = inbox->priority_mapping, .mapping = inbox->mapping,
    };
    if (inbox->motion_profile_pending) {
        request->is_motion_profile=true;
        request->profile=inbox->latest_motion.profile;
        inbox->motion_profile_pending=false;
    }
    inbox->priority_pending = false;
    inbox->priority_mapping = false;
    return true;
}

bool app_motor_control_inbox_take_next(app_motor_control_inbox_t *inbox,
                                       app_motor_control_request_t *request,
                                       bool *priority)
{
    if (!inbox || !request || !priority) {
        return false;
    }
    if (app_motor_control_inbox_take_priority(inbox, request)) {
        *priority = true;
        return true;
    }
    if (inbox->motion_stop_pending) {
        *request=(app_motor_control_request_t){.is_motion_stop=true,.motion_epoch=inbox->motion_stop_epoch};
        inbox->motion_stop_pending=false;
        *priority=false; return true;
    }
    if (inbox->count == 0) {
        if (inbox->manual_pending) {
            *request = inbox->latest_manual;
            inbox->manual_pending = false;
            *priority = false;
            return true;
        }
        if (inbox->motion_pending) {
            *request=inbox->latest_motion; inbox->motion_pending=false;
            *priority=false; return true;
        }
        return false;
    }
    *request = inbox->requests[inbox->head];
    inbox->head = (inbox->head + 1U) % APP_MOTOR_CONTROL_QUEUE_CAPACITY;
    --inbox->count;
    *priority = false;
    return true;
}

app_motor_control_result_t app_motor_control_inbox_manual(app_motor_control_inbox_t *inbox,
    const app_motor_control_manual_command_t *command, uint32_t received_ms)
{
    if (!inbox || !command || !command->sequence || !command->valid_for_ms ||
        command->valid_for_ms > APP_MOTOR_SAFETY_COMMAND_TIMEOUT_MS ||
        (command->source != APP_MOTOR_CONTROL_SOURCE_TOUCH &&
         command->source != APP_MOTOR_CONTROL_SOURCE_PHONE)) return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    for (unsigned i = 0; i < 3; ++i)
        if (command->axis[i] < -1000 || command->axis[i] > 1000) return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    if (inbox->priority_pending) return APP_MOTOR_CONTROL_INVALID_STATE;
    if (inbox->manual_pending) {
        const app_motor_control_manual_command_t *old = &inbox->latest_manual.manual;
        const uint32_t delta = command->sequence - old->sequence;
        if (command->epoch != old->epoch || command->source != old->source ||
            !delta || delta >= 0x80000000U) return APP_MOTOR_CONTROL_INVALID_STATE;
    }
    inbox->latest_manual = (app_motor_control_request_t) {
        .is_manual = true, .manual = *command, .received_ms = received_ms,
    };
    inbox->manual_pending = true;
    return APP_MOTOR_CONTROL_OK;
}

app_motor_control_result_t app_motor_control_inbox_configure(app_motor_control_inbox_t *inbox,
    const app_motor_control_mapping_t *mapping)
{
    if (!inbox || !app_motor_control_mapping_valid(mapping)) return APP_MOTOR_CONTROL_INVALID_ARGUMENT;
    if (inbox->priority_pending && inbox->priority_action == APP_MOTOR_CONTROL_ACTION_ESTOP)
        return APP_MOTOR_CONTROL_INVALID_STATE;
    app_motor_control_inbox_clear(inbox);
    inbox->mapping = *mapping;
    inbox->priority_action = APP_MOTOR_CONTROL_ACTION_DISARM;
    inbox->priority_mapping = true;
    inbox->priority_pending = true;
    return APP_MOTOR_CONTROL_OK;
}
