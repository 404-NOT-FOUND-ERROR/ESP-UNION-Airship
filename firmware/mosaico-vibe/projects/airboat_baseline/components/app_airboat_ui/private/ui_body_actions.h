// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
typedef struct ui_body_control ui_body_control_t;
bool ui_body_control_can_enable(ui_body_control_t *view);
bool ui_body_control_needs_installation(const ui_body_control_t *view);
bool ui_body_control_actions_active(const ui_body_control_t *view);
bool ui_body_control_set_actions(ui_body_control_t *view, bool enabled, bool prepare);
bool ui_body_control_actions_enabled(const ui_body_control_t *view);
bool ui_body_control_performing(const ui_body_control_t *view);
