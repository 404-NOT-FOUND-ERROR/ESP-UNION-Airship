// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "app_motor_control.h"
#include "app_motor_motion.h"

#define APP_MOTOR_CONTROL_QUEUE_CAPACITY 8U

typedef struct {
    bool is_motion, is_motion_profile, is_motion_prepare, is_motion_stop;
    uint32_t motion_epoch;
    bool is_command;
    bool is_pulse;
    bool is_manual;
    bool is_mapping;
    uint8_t axis;
    int16_t pulse_permille;
    app_motor_control_action_t action;
    uint32_t received_ms;
    union {
        app_motor_safety_command_t command;
        app_motor_control_manual_command_t manual;
        app_motor_control_mapping_t mapping;
        app_motor_motion_command_t motion_command;
        app_motion_profile_t profile;
    };
} app_motor_control_request_t;

typedef struct {
    app_motor_control_request_t requests[APP_MOTOR_CONTROL_QUEUE_CAPACITY];
    size_t head;
    size_t count;
    bool priority_pending;
    app_motor_control_action_t priority_action;
    bool priority_mapping;
    app_motor_control_mapping_t mapping;
    bool motion_pending, motion_stop_pending, motion_profile_pending;
    uint32_t motion_stop_epoch;
    app_motor_control_request_t latest_motion;
    bool manual_pending;
    app_motor_control_request_t latest_manual;
} app_motor_control_inbox_t;

void app_motor_control_inbox_init(app_motor_control_inbox_t *inbox);
void app_motor_control_inbox_clear(app_motor_control_inbox_t *inbox);
app_motor_control_result_t app_motor_control_inbox_post(
    app_motor_control_inbox_t *inbox, app_motor_control_action_t action);
app_motor_control_result_t app_motor_control_inbox_submit(
    app_motor_control_inbox_t *inbox, const app_motor_safety_command_t *command,
    uint32_t received_ms);
app_motor_control_result_t app_motor_control_inbox_pulse(
    app_motor_control_inbox_t *inbox, int16_t signed_permille, uint32_t received_ms);
app_motor_control_result_t app_motor_control_inbox_pulse_axis(
    app_motor_control_inbox_t *inbox, uint8_t axis, int16_t signed_permille, uint32_t received_ms);
app_motor_control_result_t app_motor_control_inbox_manual(
    app_motor_control_inbox_t *inbox, const app_motor_control_manual_command_t *command,
    uint32_t received_ms);
app_motor_control_result_t app_motor_control_inbox_configure(
    app_motor_control_inbox_t *inbox, const app_motor_control_mapping_t *mapping);
bool app_motor_control_inbox_take_next(app_motor_control_inbox_t *inbox,
                                       app_motor_control_request_t *request,
                                       bool *priority);
bool app_motor_control_inbox_take_priority(app_motor_control_inbox_t *inbox,
                                           app_motor_control_request_t *request);
