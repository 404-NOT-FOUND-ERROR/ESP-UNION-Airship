// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "host_runtime.h"
typedef struct { const char *question, *kind, *action, *note; int value; } esp_mcp_property_list_t;
typedef struct { bool error; char text[8192]; } esp_mcp_tool_result_t;
typedef struct { int unused; } esp_mcp_property_t;
typedef esp_err_t (*esp_mcp_tool_callback_ex_t)(const esp_mcp_property_list_t *, esp_mcp_tool_result_t *);
typedef struct { esp_mcp_tool_callback_ex_t callback; esp_mcp_property_t *properties[3]; unsigned count; bool time, save, find, activity, device; } esp_mcp_tool_t;
esp_mcp_tool_t *esp_mcp_tool_create_ex(const char *,const char *,const char *,esp_mcp_tool_callback_ex_t);
esp_err_t esp_mcp_tool_add_property(esp_mcp_tool_t *,esp_mcp_property_t *);
esp_err_t esp_mcp_tool_set_task_support(esp_mcp_tool_t *,const char *);
esp_err_t esp_mcp_add_tool(esp_mcp_t *,esp_mcp_tool_t *);
esp_err_t esp_mcp_tool_destroy(esp_mcp_tool_t *);
esp_err_t esp_mcp_tool_result_set_is_error(esp_mcp_tool_result_t *,bool);
esp_err_t esp_mcp_tool_result_add_text(esp_mcp_tool_result_t *,const char *);
