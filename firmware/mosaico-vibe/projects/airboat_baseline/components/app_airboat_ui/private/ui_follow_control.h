// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "ui_body_control.h"
#include "ui_presence.h"
#include "app_visual_follow.h"
#include "app_xiaozhi_device.h"
typedef enum { UI_FOLLOW_OFF, UI_FOLLOW_CENTER, UI_FOLLOW_ACQUIRE, UI_FOLLOW_RUN,
    UI_FOLLOW_HEAD, UI_FOLLOW_FAILED } ui_follow_phase_t;
typedef enum { UI_FOLLOW_READY, UI_FOLLOW_MISSING, UI_FOLLOW_SAVE, UI_FOLLOW_INSTALL,
    UI_FOLLOW_CAMERA_DIRECTION, UI_FOLLOW_HEAD_DIRECTION, UI_FOLLOW_THRUST,
    UI_FOLLOW_PCA, UI_FOLLOW_HEIGHT, UI_FOLLOW_HEAD_START, UI_FOLLOW_SETTINGS_READ,
    UI_FOLLOW_PERIPHERAL_READ, UI_FOLLOW_TARGET_LOST, UI_FOLLOW_CAMERA_LOST,
    UI_FOLLOW_POSTURE, UI_FOLLOW_HEAD_TIMEOUT, UI_FOLLOW_PREPARE_TIMEOUT,
    UI_FOLLOW_PREPARE_LOST, UI_FOLLOW_MOTOR_REJECTED, UI_FOLLOW_CONTEXT_STOP,
    UI_FOLLOW_PCA_LOST, UI_FOLLOW_HEIGHT_LOST } ui_follow_issue_t;
typedef struct {
    ui_body_control_t *body;
    app_visual_follow_t core;
    app_visual_follow_output_t output;
    app_motor_motion_command_t command;
    app_peripherals_snapshot_t head;
    app_person_follow_rect_t boxes[APP_PERSON_FOLLOW_BOX_CAPACITY];
    ui_follow_phase_t phase;
    ui_follow_issue_t issue;
    uint32_t started_ms,changed_ms,settled_since_ms,preparing_since_ms;
    uint64_t sequence;
    int target_head;
    bool requested_head,was_prepared;
} ui_follow_control_t;
void ui_follow_control_init(ui_follow_control_t *s,ui_body_control_t *body);
bool ui_follow_control_start(ui_follow_control_t *s,uint32_t now_ms);
void ui_follow_control_stop(ui_follow_control_t *s);
bool ui_follow_control_enabled(const ui_follow_control_t *s);
const char *ui_follow_control_issue_text(ui_follow_issue_t issue);
void ui_follow_control_tick(ui_follow_control_t *s,const ui_presence_t *camera,bool allowed,
    uint64_t now_us);
const char *ui_follow_control_status(const ui_follow_control_t *s);
app_voice_device_reply_t ui_follow_control_apply(void *context,const app_voice_device_request_t *request);
