// SPDX-License-Identifier: Apache-2.0
/* Existing session worker tests isolate the network owner. Tools are tested separately. */
#include "session_tools.h"
esp_err_t session_tools_create(session_tools_turn_t turn, void *context,
    const app_xiaozhi_tools_t *tools, session_tools_handle_t *out)
{ (void)turn; (void)context; (void)tools; (void)out; return ESP_OK; }
esp_err_t session_tools_open(session_tools_handle_t s, esp_xiaozhi_chat_handle_t chat, esp_mcp_t *mcp, uint32_t connection)
{ (void)s; (void)chat; (void)mcp; (void)connection; return ESP_OK; }
void session_tools_note_user_text(session_tools_handle_t s, uint32_t generation, const char *text)
{ (void)s; (void)generation; (void)text; }
esp_err_t session_tools_dispatch(const char *payload, const char *session, void *context)
{ (void)payload; (void)session; (void)context; return ESP_OK; }
esp_err_t session_tools_dispatch_prompt(const char *payload, const char *session, void *context)
{ return session_tools_dispatch(payload, session, context); }
esp_err_t session_tools_quiesce(session_tools_handle_t s, uint32_t timeout)
{ (void)s; (void)timeout; return ESP_OK; }
void session_tools_read(session_tools_handle_t s, app_xiaozhi_snapshot_t *out)
{ (void)s; (void)out; }
void session_tools_service_time(session_tools_handle_t s, app_voice_time_apply_t fn, void *context)
{ (void)s; (void)fn; (void)context; }
void session_tools_service_device(session_tools_handle_t s, app_voice_device_apply_t fn, void *context)
{ (void)s; (void)fn; (void)context; }
uint32_t session_tools_handoff(session_tools_handle_t s) { (void)s; return 0U; }
esp_err_t session_tools_destroy(session_tools_handle_t *s)
{ (void)s; return ESP_OK; }
