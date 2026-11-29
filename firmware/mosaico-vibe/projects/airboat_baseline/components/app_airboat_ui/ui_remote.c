// SPDX-License-Identifier: Apache-2.0
#include "ui_remote.h"
#include "bundle_gsp.h"
#include <stdio.h>
#include <string.h>

void ui_remote_init(ui_remote_t *v, esp_gsp_handle_t ui, app_remote_handle_t service)
{
    memset(v, 0, sizeof(*v));
    v->ui = ui; v->service = service;
}
void ui_remote_close(ui_remote_t *v)
{
    if (v->service) (void)app_remote_set_open(v->service, false);
}
void ui_remote_toggle(ui_remote_t *v)
{
    if (!v->service) return;
    if (app_remote_read(v->service, &v->snapshot) == APP_REMOTE_OK)
        (void)app_remote_set_open(v->service, !v->snapshot.open);
}
esp_gsp_err_t ui_remote_tick(ui_remote_t *v)
{
    if (!v->service) return ESP_GSP_OK;
    if (app_remote_read(v->service, &v->snapshot) != APP_REMOTE_OK) return ESP_GSP_ERR_INVALID_STATE;
    const app_remote_snapshot_t *s = &v->snapshot;
    const char *status = s->error ? "请连接 Wi-Fi 后重新开启" : s->timed_out ? "连接已结束 · 重新开启" :
        !s->open ? "连接同一个 Wi-Fi 后开启" : !s->serving ? "正在开启" :
        s->fault ? "接口异常 · 停止控制" : s->estop ? "急停已锁定 · 手机复位" :
        s->pending ? "正在准备" : s->ready ? "手机已准备 · 按住转动" :
        s->paired ? "手机已连接 · 点准备" : "手机输入配对码";
    esp_gsp_err_t err;
    if (strcmp(status, v->status)) {
        err = gsp_airboat_remote_status_set_text(v->ui, status);
        if (err != ESP_GSP_OK) return err;
        snprintf(v->status, sizeof(v->status), "%s", status);
    }
    const char *url = s->open ? s->url : "";
    if (strcmp(url, v->url)) {
        err = gsp_airboat_remote_url_set_text(v->ui, url);
        if (err != ESP_GSP_OK) return err;
        snprintf(v->url, sizeof(v->url), "%s", url);
    }
    const char *code = s->open && !s->paired ? s->code : "";
    if (strcmp(code, v->code)) {
        err = gsp_airboat_remote_code_set_text(v->ui, code);
        if (err != ESP_GSP_OK) return err;
        snprintf(v->code, sizeof(v->code), "%s", code);
    }
    if (s->open != v->button_open) {
        err = gsp_airboat_remote_toggle_text_set_text(v->ui, s->open ? "关闭遥控" : "开启遥控");
        if (err != ESP_GSP_OK) return err;
        v->button_open = s->open;
    }
    return ESP_GSP_OK;
}
