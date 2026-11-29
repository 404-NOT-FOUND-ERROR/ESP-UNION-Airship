// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "app_vision.h"

/** Platform capability gate; host implements the same session as synthetic frames. */
esp_err_t app_follow_source_start(uint32_t epoch, bool preview, app_vision_handle_t *handle);
