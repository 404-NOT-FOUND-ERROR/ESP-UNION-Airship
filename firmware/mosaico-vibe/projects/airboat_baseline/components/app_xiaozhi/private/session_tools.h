// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "esp_xiaozhi_chat.h"
#include "app_xiaozhi.h"

typedef struct session_tools *session_tools_handle_t;
typedef uint32_t (*session_tools_turn_t)(void *context);

esp_err_t session_tools_create(session_tools_turn_t turn, void *context,
    const app_xiaozhi_tools_t *tools, session_tools_handle_t *out);
esp_err_t session_tools_open(session_tools_handle_t handle, esp_xiaozhi_chat_handle_t chat,
    esp_mcp_t *mcp, uint32_t connection);
/** Store only an explicit local music-title hint for the current voice turn. */
void session_tools_note_user_text(session_tools_handle_t handle, uint32_t generation,
    const char *text);
/** Network callback: bounded copy/enqueue only. */
esp_err_t session_tools_dispatch(const char *payload, const char *session, void *context);
esp_err_t session_tools_dispatch_prompt(const char *payload, const char *session, void *context);
/** Close admission first, join current work, then drain. Retains on timeout. */
esp_err_t session_tools_quiesce(session_tools_handle_t handle, uint32_t timeout_ms);
void session_tools_read(session_tools_handle_t handle, app_xiaozhi_snapshot_t *out);
void session_tools_service_time(session_tools_handle_t handle, app_voice_time_apply_t apply, void *context);
void session_tools_service_device(session_tools_handle_t handle, app_voice_device_apply_t apply, void *context);
uint32_t session_tools_handoff(session_tools_handle_t handle);
esp_err_t session_tools_destroy(session_tools_handle_t *handle);
