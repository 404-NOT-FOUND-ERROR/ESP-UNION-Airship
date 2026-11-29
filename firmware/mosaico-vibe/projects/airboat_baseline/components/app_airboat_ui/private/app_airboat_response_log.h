// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "app_response.h"
void app_airboat_response_log(app_response_event_kind_t event,
    const app_response_snapshot_t *response, uint32_t now_ms);
