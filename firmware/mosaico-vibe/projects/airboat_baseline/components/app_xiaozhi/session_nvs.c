// SPDX-License-Identifier: Apache-2.0
#include "esp_xiaozhi_nvs_ops.h"
#include "session_policy.h"
#include "nvs.h"

static esp_err_t open_namespace(const char *name,bool write,nvs_ops_handle_t *out)
{
    const char *mapped=session_nvs_namespace(name);
    if (!mapped) return ESP_ERR_INVALID_ARG;
    return nvs_open(mapped,write ? NVS_READWRITE : NVS_READONLY,out);
}
/* Immutable for the lifetime of the upstream singleton; installed before init. */
void session_nvs_register(void)
{
    static const esp_xiaozhi_nvs_ops_t ops={
        .nvs_open=open_namespace,.nvs_close=nvs_close,.nvs_commit=nvs_commit,
        .nvs_get_str=nvs_get_str,.nvs_set_str=nvs_set_str,.nvs_get_i32=nvs_get_i32,
        .nvs_set_i32=nvs_set_i32,.nvs_erase_key=nvs_erase_key,.nvs_erase_all=nvs_erase_all,
    };
    esp_xiaozhi_nvs_ops_register(&ops);
}
