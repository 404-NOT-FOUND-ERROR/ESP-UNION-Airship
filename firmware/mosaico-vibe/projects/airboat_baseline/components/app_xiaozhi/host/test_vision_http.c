// SPDX-License-Identifier: Apache-2.0
/* Compile the production HTTPS upload against a deterministic socket fixture. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_http_client.h"
#include "esp_heap_caps.h"
#include "esp_crt_bundle.h"
#include "esp_xiaozhi_board.h"
#include "esp_xiaozhi_vision.h"

struct host_http { esp_http_client_config_t config; };
static struct {
    uint32_t clock, performs, again;
    unsigned clients, buffers;
    int status;
    bool cancel, cancel_on_perform, header_failure, alloc_failure, never_ready;
    const char *response;
} f;
int64_t esp_timer_get_time(void) { return (int64_t)f.clock * 1000LL; }
void vTaskDelay(TickType_t ticks) { f.clock += ticks; }
size_t strlcpy(char *out, const char *in, size_t size)
{ size_t n = strlen(in); if (size) { size_t c = n < size - 1 ? n : size - 1; memcpy(out, in, c); out[c] = 0; } return n; }
esp_err_t esp_crt_bundle_attach(void *config) { (void)config; return ESP_OK; }
void *heap_caps_calloc_prefer(size_t count, size_t size, size_t caps, ...)
{ (void)caps; if (f.alloc_failure) return NULL; ++f.buffers; return calloc(count, size); }
void heap_caps_free(void *value) { assert(f.buffers && value); --f.buffers; free(value); }
esp_err_t esp_xiaozhi_chat_get_board_info(esp_xiaozhi_chat_board_info_t *out)
{ strcpy(out->uuid, "fixture-client"); strcpy(out->mac_address, "00:00:00:00:00:00"); return ESP_OK; }
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *config)
{
    assert(config->is_async && config->timeout_ms == 1000 && config->crt_bundle_attach == esp_crt_bundle_attach);
    esp_http_client_handle_t client = calloc(1U, sizeof(*client)); assert(client);
    client->config = *config; ++f.clients; return client;
}
esp_err_t esp_http_client_set_header(esp_http_client_handle_t client, const char *key, const char *value)
{ assert(client && key && value); return f.header_failure ? ESP_ERR_NO_MEM : ESP_OK; }
esp_err_t esp_http_client_set_post_field(esp_http_client_handle_t client, const char *body, int size)
{
    assert(client && size > 4 && strstr(body, "name=\"question\"") && strstr(body, "What is this?"));
    assert(strstr(body, "Content-Type: image/jpeg") && !memcmp(body + size - 4, "--\r\n", 4)); return ESP_OK;
}
esp_err_t esp_http_client_perform(esp_http_client_handle_t client)
{
    ++f.performs; if (f.cancel_on_perform) f.cancel = true;
    if (f.never_ready || f.performs <= f.again) return ESP_ERR_HTTP_EAGAIN;
    esp_http_client_event_t event = {.event_id = HTTP_EVENT_ON_DATA, .user_data = client->config.user_data,
        .data = f.response, .data_len = (int)strlen(f.response)};
    return client->config.event_handler(&event);
}
int esp_http_client_get_status_code(esp_http_client_handle_t client) { assert(client); return f.status; }
esp_err_t esp_http_client_cleanup(esp_http_client_handle_t client)
{ assert(f.clients && client); --f.clients; free(client); return ESP_OK; }
static bool cancelled(void *context) { assert(context == &f); return f.cancel; }
static void setup(void) { assert(!f.clients && !f.buffers); memset(&f, 0, sizeof(f)); f.status = 200; f.response = "a cup"; }
static esp_err_t explain(const char *url, uint32_t deadline, char *out, size_t size, size_t *length)
{
    static const uint8_t jpeg[] = {0xff, 0xd8, 0xff, 0xd9};
    esp_xiaozhi_vision_t vision;
    assert(esp_xiaozhi_vision_init(&vision, url, "fixture") == ESP_OK);
    const esp_xiaozhi_camera_options_t options = {.timeout_ms = deadline, .cancelled = cancelled, .context = &f};
    return esp_xiaozhi_vision_explain_jpeg_with_options(&vision, "host", "camera.jpg", "What is this?",
        jpeg, sizeof(jpeg), out, size, length, &options);
}
int main(void)
{
    char out[64]; size_t length = 99U;
    setup(); f.again = 3U;
    assert(explain("https://example.invalid/vision", 1000U, out, sizeof(out), &length) == ESP_OK);
    assert(!strcmp(out, "a cup") && length == 5U && f.performs == 4U && f.clock == 60U);
    setup(); f.cancel = true; strcpy(out, "old"); length = 99U;
    assert(explain("https://example.invalid/vision", 1000U, out, sizeof(out), &length) == ESP_ERR_INVALID_STATE);
    assert(!out[0] && !length && !f.performs);
    setup(); f.cancel_on_perform = true; f.again = 2U;
    assert(explain("https://example.invalid/vision", 1000U, out, sizeof(out), &length) == ESP_ERR_INVALID_STATE);
    assert(!out[0] && !length && f.performs == 1U);
    setup(); f.never_ready = true;
    assert(explain("https://example.invalid/vision", 50U, out, sizeof(out), &length) == ESP_ERR_TIMEOUT);
    assert(f.clock == 60U && !out[0] && !length);
    setup(); f.response = "a response too large";
    assert(explain("https://example.invalid/vision", 1000U, out, 6U, &length) == ESP_ERR_INVALID_SIZE);
    assert(!out[0] && !length);
    setup(); f.status = 401;
    assert(explain("https://example.invalid/vision", 1000U, out, sizeof(out), &length) == ESP_FAIL);
    assert(!out[0] && !length);
    setup(); f.header_failure = true;
    assert(explain("https://example.invalid/vision", 1000U, out, sizeof(out), &length) == ESP_ERR_NO_MEM);
    assert(!f.performs && !out[0] && !length);
    setup(); f.alloc_failure = true;
    assert(explain("https://example.invalid/vision", 1000U, out, sizeof(out), &length) == ESP_ERR_NO_MEM);
    setup();
    assert(explain("http://example.invalid/vision", 1000U, out, sizeof(out), &length) == ESP_ERR_NOT_SUPPORTED);
    assert(explain("https://example.invalid/vision", 0U, out, sizeof(out), &length) == ESP_ERR_INVALID_ARG);
    assert(!f.clients && !f.buffers && !f.performs && !out[0] && !length);
    puts("vision HTTPS: 9 scenario groups passed (TLS, multipart, retries, cancel, timeout, overflow, status and cleanup)");
    return 0;
}
