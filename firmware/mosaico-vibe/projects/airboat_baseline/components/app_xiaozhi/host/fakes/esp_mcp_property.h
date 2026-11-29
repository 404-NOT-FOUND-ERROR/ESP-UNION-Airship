// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "esp_mcp_tool.h"
#define ESP_MCP_PROPERTY_TYPE_STRING 3
#define ESP_MCP_PROPERTY_TYPE_INT 2
esp_mcp_property_t *esp_mcp_property_create(const char *,int);
esp_mcp_property_t *esp_mcp_property_create_with_int(const char *,int);
esp_mcp_property_t *esp_mcp_property_create_with_string(const char *,const char *);
esp_err_t esp_mcp_property_destroy(esp_mcp_property_t *);
const char *esp_mcp_property_list_get_property_string(const esp_mcp_property_list_t *,const char *);
int esp_mcp_property_list_get_property_int(const esp_mcp_property_list_t *,const char *);
