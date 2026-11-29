"""Reproduce the pinned esp_xiaozhi import and the reviewed AirBoat patches."""
from pathlib import Path
import difflib
import hashlib
import json
import shutil

APP = Path(__file__).resolve().parents[1]
ROOT = APP.parents[3]
SOURCE = ROOT / "references/esp-xiaozhi-0.1.3_1"
DEST = APP / "third_party/esp_xiaozhi"


def replace(path, before, after):
    text = path.read_text(encoding="utf8")
    if text.count(before) != 1:
        raise RuntimeError(f"Unexpected upstream context in {path}: {before[:70]}")
    path.write_text(text.replace(before, after), encoding="utf8", newline="\n")


def patch_lifetime(chat):
    """Keep the owner valid until transport callbacks and UDP work have joined."""
    replace(chat,
        '        ESP_LOGW(TAG, "Failed to stop chat runtime during deinit: %s", esp_err_to_name(ret));',
        '        ESP_LOGW(TAG, "Failed to stop chat runtime during deinit: %s", esp_err_to_name(ret));\n        return ret; /* Retain handle; owner retries teardown before freeing. */')
    replace(chat,
        '            ESP_LOGE(TAG, "Timed out waiting for audio input task to exit; continuing best-effort cleanup");\n            if (ret == ESP_OK) {\n                ret = ESP_ERR_TIMEOUT;\n            }',
        '            ESP_LOGE(TAG, "Timed out waiting for audio input task to exit; retain handle");\n            return ESP_ERR_TIMEOUT;')
    replace(chat,
        '    ESP_RETURN_ON_FALSE(xiaozhi_chat->event_group_handle, ESP_ERR_NO_MEM, TAG, "Failed to create event group");',
        '    if (!xiaozhi_chat->event_group_handle) { free(xiaozhi_chat); return ESP_ERR_NO_MEM; }')
    replace(chat,
        '        ESP_RETURN_ON_FALSE(xiaozhi_chat->udp, ESP_ERR_NO_MEM, TAG, "Failed to allocate UDP context");',
        '        if (!xiaozhi_chat->udp) { vEventGroupDelete(xiaozhi_chat->event_group_handle); free(xiaozhi_chat); return ESP_ERR_NO_MEM; }')
    replace(chat,
        '        ESP_RETURN_ON_FALSE(xiaozhi_chat->udp->channel_mutex, ESP_ERR_NO_MEM, TAG, "Failed to create mutex");',
        '        if (!xiaozhi_chat->udp->channel_mutex) { free(xiaozhi_chat->udp); vEventGroupDelete(xiaozhi_chat->event_group_handle); free(xiaozhi_chat); return ESP_ERR_NO_MEM; }')
    replace(chat,
        '        ESP_RETURN_ON_FALSE(xiaozhi_chat->udp->audio_receive_events, ESP_ERR_NO_MEM, TAG, "Failed to create receive event group");',
        '        if (!xiaozhi_chat->udp->audio_receive_events) { vSemaphoreDelete(xiaozhi_chat->udp->channel_mutex); free(xiaozhi_chat->udp); vEventGroupDelete(xiaozhi_chat->event_group_handle); free(xiaozhi_chat); return ESP_ERR_NO_MEM; }')
    # Kconfig leaves disabled booleans undefined; the upstream uses this in C expressions.
    replace(chat, '#include <esp_heap_caps.h>',
        '#include <esp_heap_caps.h>\n#ifndef CONFIG_XIAOZHI_STACK_IN_PSRAM\n#define CONFIG_XIAOZHI_STACK_IN_PSRAM 0\n#endif')


def main():
    if DEST.exists():
        raise RuntimeError("Vendor directory already exists; inspect it before regenerating")
    shutil.copytree(SOURCE, DEST)
    board = DEST / "src/esp_xiaozhi_board.c"
    replace(board, "    if (ret) {\n        uint8_t uuid[16]", "    if (ret == ESP_OK && board_info->uuid[0] == '\\0') {\n        uint8_t uuid[16]")
    replace(board, '        esp_xiaozhi_chat_keystore_set_string(&xiaozhi_chat_keystore, "uuid", board_info->uuid);',
            '        ret = esp_xiaozhi_chat_keystore_set_string(&xiaozhi_chat_keystore, "uuid", board_info->uuid);')
    replace(board, '    esp_xiaozhi_chat_keystore_commit(&xiaozhi_chat_keystore);\n    esp_xiaozhi_chat_keystore_deinit(&xiaozhi_chat_keystore);',
            '    if (ret == ESP_OK) ret = esp_xiaozhi_chat_keystore_commit(&xiaozhi_chat_keystore);\n    esp_xiaozhi_chat_keystore_deinit(&xiaozhi_chat_keystore);\n    ESP_RETURN_ON_ERROR(ret, TAG, "Failed to persist device UUID");')
    ws = DEST / "src/esp_xiaozhi_websocket.c"
    replace(ws, '&& fin && websocket->payload.buf == NULL)',
            '&& fin && payload_offset == 0 && data_len == payload_len && websocket->payload.buf == NULL)')
    replace(ws, '        if (fin) {', '        if (fin && websocket->payload.len == (size_t)payload_len) {')
    replace(ws, '.disable_auto_reconnect = false,', '.disable_auto_reconnect = true,')
    replace(ws, '.enable_close_reconnect = true,', '.enable_close_reconnect = false,')
    replace(ws, 'strlen(text), portMAX_DELAY);', 'strlen(text), pdMS_TO_TICKS(1000));')
    replace(ws, 'data_len, portMAX_DELAY);', 'data_len, pdMS_TO_TICKS(1000));')
    text = ws.read_text(encoding="utf8")
    text = text.replace('if (sent < 0) {', 'if (sent != (int)strlen(text)) {', 1)
    text = text.replace('if (sent < 0) {', 'if (sent != (int)data_len) {', 1)
    ws.write_text(text, encoding="utf8", newline="\n")
    # Only v1 carries raw Opus in this upstream implementation. Reject v2/v3
    # instead of advertising headers whose binary envelope is not implemented.
    replace(ws, '    snprintf(websocket->protocol_version, sizeof(websocket->protocol_version), "%d", protocol_version);',
            '    ESP_RETURN_ON_FALSE(protocol_version == 1, ESP_ERR_NOT_SUPPORTED, TAG, "WebSocket protocol v1 required");\n    snprintf(websocket->protocol_version, sizeof(websocket->protocol_version), "%d", protocol_version);')
    info = DEST / "src/esp_xiaozhi_info.c"
    replace(info, '    case HTTP_EVENT_ON_FINISH:\n',
            '    case HTTP_EVENT_ON_FINISH:\n        if (esp_http_client_get_status_code(evt->client) < 200 || esp_http_client_get_status_code(evt->client) >= 300) {\n            ctx->result = ESP_ERR_INVALID_RESPONSE;\n            return ctx->result;\n        }\n')
    replace(info, '    esp_http_client_cleanup(http_client);', '    if (http_client) esp_http_client_cleanup(http_client);')
    # Public negotiated parameters keep application adapters outside private ABI.
    chat = DEST / "src/esp_xiaozhi_chat.c"
    replace(chat, '    int server_sample_rate;', '    bool server_audio_valid;\n    int server_sample_rate;')
    for field, event in [('true', 'CONNECTED'), ('false', 'DISCONNECTED')]:
        replace(chat, f'    xiaozhi_chat->chat_connected = {field};',
                f'    xiaozhi_chat->chat_connected = {field};\n\n    if (xiaozhi_chat->event_callback) xiaozhi_chat->event_callback(\n        ESP_XIAOZHI_CHAT_EVENT_CHAT_{event}, NULL, xiaozhi_chat->event_callback_ctx);')
    start = '    const cJSON *audio_params = cJSON_GetObjectItem(root, "audio_params");'
    # Actual upstream uses cJSON * rather than const in some package releases.
    data = chat.read_text(encoding="utf8")
    if start not in data: start = '    cJSON *audio_params = cJSON_GetObjectItem(root, "audio_params");'
    if start not in data: raise RuntimeError("Missing hello audio params")
    pos = data.index(start)
    end = data.index('    if (strcmp(transport->valuestring, "udp") == 0)', pos)
    new = '''    const cJSON *audio_params = cJSON_GetObjectItem(root, "audio_params");
    const cJSON *rate = cJSON_GetObjectItem(audio_params, "sample_rate");
    const cJSON *frame = cJSON_GetObjectItem(audio_params, "frame_duration");
    const cJSON *format = cJSON_GetObjectItem(audio_params, "format");
    const cJSON *channels = cJSON_GetObjectItem(audio_params, "channels");
    if (!cJSON_IsNumber(rate) || !cJSON_IsNumber(frame) ||
        !cJSON_IsString(format) || strcmp(format->valuestring, "opus") != 0 ||
        !cJSON_IsNumber(channels) || channels->valueint != 1 ||
        (rate->valueint != 8000 && rate->valueint != 12000 && rate->valueint != 16000 &&
         rate->valueint != 24000 && rate->valueint != 48000) ||
        (frame->valueint != 10 && frame->valueint != 20 && frame->valueint != 40 && frame->valueint != 60)) {
        ESP_LOGE(TAG, "Unsupported server audio parameters");
        return ESP_ERR_NOT_SUPPORTED;
    }
    xiaozhi_chat->server_sample_rate = rate->valueint;
    xiaozhi_chat->server_frame_duration = frame->valueint;
    xiaozhi_chat->server_audio_valid = true;

'''
    data = data[:pos] + new + data[end:]
    data = data.replace('    xiaozhi_chat->error_occurred = false;\n    memset(xiaozhi_chat->session_id',
                        '    xiaozhi_chat->error_occurred = false;\n    xiaozhi_chat->server_audio_valid = false;\n    memset(xiaozhi_chat->session_id', 1)
    data += '''
esp_err_t esp_xiaozhi_chat_get_audio_params(esp_xiaozhi_chat_handle_t handle,
                                          esp_xiaozhi_chat_audio_t *out)
{
    if (!handle || !out) return ESP_ERR_INVALID_ARG;
    esp_xiaozhi_chat_t *chat = (esp_xiaozhi_chat_t *)handle;
    if (!chat->server_audio_valid) return ESP_ERR_INVALID_STATE;
    *out = (esp_xiaozhi_chat_audio_t){.format="opus", .channels=1,
        .sample_rate=chat->server_sample_rate, .frame_duration=chat->server_frame_duration};
    return ESP_OK;
}
'''
    chat.write_text(data, encoding="utf8", newline="\n")
    patch_lifetime(chat)
    header = DEST / "include/esp_xiaozhi_chat.h"
    replace(header, '} esp_xiaozhi_chat_event_t;',
            '    ESP_XIAOZHI_CHAT_EVENT_CHAT_CONNECTED,           /*!< AirBoat patch: direct callback, no data. */\n    ESP_XIAOZHI_CHAT_EVENT_CHAT_DISCONNECTED,        /*!< AirBoat patch: direct callback, no data. */\n} esp_xiaozhi_chat_event_t;')
    replace(header, '#ifdef __cplusplus\n}\n#endif  /* __cplusplus */',
            '/** Owner-only after successful open; copy validated mono Opus parameters. */\nesp_err_t esp_xiaozhi_chat_get_audio_params(esp_xiaozhi_chat_handle_t handle, esp_xiaozhi_chat_audio_t *out);\n\n#ifdef __cplusplus\n}\n#endif  /* __cplusplus */')
    files = []
    diff = []
    for f in sorted(SOURCE.rglob('*')):
        if not f.is_file(): continue
        rel = f.relative_to(SOURCE)
        dst = DEST / rel
        base, patched = f.read_bytes(), dst.read_bytes()
        files.append({'path':rel.as_posix(), 'upstream_sha256':hashlib.sha256(base).hexdigest(),
                      'vendored_sha256':hashlib.sha256(patched).hexdigest()})
        if base != patched:
            diff.extend(difflib.unified_diff(base.decode('utf8').splitlines(True),patched.decode('utf8').splitlines(True),
                                          fromfile='a/'+rel.as_posix(),tofile='b/'+rel.as_posix()))
    (APP/'third_party/esp_xiaozhi-airboat.patch').write_text(''.join(diff),encoding='utf8',newline='\n')
    (APP/'third_party/esp_xiaozhi-source.json').write_text(json.dumps({
        'version':'0.1.3~1','upstream_commit':'12ba34b0d5db3f6811f80c2de2dd292ddc29ef1b',
        'files':files},indent=2)+'\n',encoding='utf8')
    print(f'Imported {len(files)} pinned files with a reviewable patch')


if __name__ == '__main__':
    main()
