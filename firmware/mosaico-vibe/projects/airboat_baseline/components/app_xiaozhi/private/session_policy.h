// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stdint.h>
#define SESSION_REGISTER_INTERVAL_MS 10000U
#define SESSION_CONNECT_TIMEOUT_MS 15000U
bool session_audio_supported(uint32_t rate,uint32_t frame_ms,uint32_t channels);
bool session_event_current(uint32_t current,uint32_t event);
bool session_binding_code(const char *source,char *out,uint32_t capacity);
const char *session_nvs_namespace(const char *upstream);
