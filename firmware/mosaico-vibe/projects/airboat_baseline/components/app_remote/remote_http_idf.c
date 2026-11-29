// SPDX-License-Identifier: Apache-2.0
#include "remote_internal.h"
#include "remote_http_address.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "lwip/sockets.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

extern const char remote_html_start[] asm("_binary_remote_html_start");
extern const char remote_html_end[] asm("_binary_remote_html_end");
struct remote_http {
    httpd_handle_t server;
    struct app_remote *owner;
    bool logged_accepted, logged_rejected;
    char body[REMOTE_REQUEST_BYTES], response[REMOTE_RESPONSE_BYTES], host[64], origin[72];
    uint8_t chunk[REMOTE_PHOTO_CHUNK];
};

static bool allowed(httpd_req_t *request, bool mutation)
{
    remote_http_t *h = request->user_ctx;
    struct sockaddr_storage local = {0};
    socklen_t length = sizeof(local);
    if (getsockname(httpd_req_to_sockfd(request), (struct sockaddr *)&local, &length) ||
        httpd_req_get_hdr_value_str(request, "Host", h->host, sizeof(h->host)) != ESP_OK)
        return false;
    remote_os_lock(h->owner->os);
    const bool active = h->owner->desired && h->owner->connected;
    const bool host_matches = !strcmp(h->host, h->owner->view.url+7);
    const bool destination_matches = remote_http_local_ipv4_matches(
        (const struct sockaddr *)&local, length, inet_addr(h->owner->net.ip));
    remote_os_unlock(h->owner->os);
    if (!active || !host_matches || !destination_matches) {
        if (!h->logged_rejected) {
            ESP_LOGW("airboat_remote", "HTTP rejected: family=%d active=%d host=%d destination=%d",
                local.ss_family, active, host_matches, destination_matches);
            h->logged_rejected = true;
        }
        return false;
    }
    if (!h->logged_accepted) {
        ESP_LOGI("airboat_remote", "HTTP station accepted: family=%d", local.ss_family);
        h->logged_accepted = true;
    }
    if (!mutation) return true;
    char marker[4];
    return httpd_req_get_hdr_value_str(request, "Origin", h->origin, sizeof(h->origin)) == ESP_OK &&
        remote_http_origin(h->host, h->origin) &&
        httpd_req_get_hdr_value_str(request, "X-AirBoat-Control", marker, sizeof(marker)) == ESP_OK &&
        !strcmp(marker, "1");
}
static void headers(httpd_req_t *request)
{
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");
    httpd_resp_set_hdr(request, "Referrer-Policy", "no-referrer");
    httpd_resp_set_hdr(request, "Content-Security-Policy",
        "default-src 'none'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; connect-src 'self'; img-src data: blob:; frame-ancestors 'none'; form-action 'none'");
}
static esp_err_t page(httpd_req_t *request)
{
    if (!allowed(request, false)) return httpd_resp_send_err(request, HTTPD_403_FORBIDDEN, "Remote closed");
    headers(request);
    httpd_resp_set_type(request, "text/html; charset=utf-8");
    return httpd_resp_send(request, remote_html_start, remote_html_end-remote_html_start-1);
}
static esp_err_t api(httpd_req_t *request)
{
    remote_http_t *h = request->user_ctx;
    if (!allowed(request, true)) return httpd_resp_send_err(request, HTTPD_403_FORBIDDEN, "Open the device address");
    if (!request->content_len || request->content_len >= sizeof(h->body))
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Invalid frame");
    size_t received = 0;
    while (received < request->content_len) {
        const int count = httpd_req_recv(request, h->body+received, request->content_len-received);
        if (count <= 0) return ESP_FAIL; /* No partial frame reaches the controller. */
        received += (unsigned)count;
    }
    h->body[received] = 0;
    const bool photo = !strcmp(request->uri, "/photo");
    size_t bytes = 0;
    bool csi=false;
#if CONFIG_ESP_WIFI_CSI_ENABLED
    csi=!strcmp(request->uri,"/csi");
    const int code=csi ? remote_dispatch_csi(h->owner,h->body,received,(char *)h->chunk,sizeof(h->chunk),&bytes) : photo ?
#else
    const int code=photo ?
#endif
        remote_dispatch_photo(h->owner, h->body, received, h->chunk, &bytes) :
        remote_dispatch(h->owner, h->body, received, h->response, sizeof(h->response));
    memset(h->body, 0, sizeof(h->body));
    headers(request);
    httpd_resp_set_status(request, code == 200 ? "200 OK" : code == 403 ? "403 Forbidden" :
        code == 429 ? "429 Too Many Requests" : code == 400 ? "400 Bad Request" : "409 Conflict");
    httpd_resp_set_type(request,csi ? "application/x-ndjson" : photo ? "application/octet-stream" : "application/json; charset=utf-8");
    const esp_err_t error = (photo || csi) ?
        httpd_resp_send(request, (const char *)h->chunk, code == 200 ? bytes : 0) :
        httpd_resp_sendstr(request, h->response);
    memset(h->chunk, 0, sizeof(h->chunk));
    memset(h->response, 0, sizeof(h->response));
    return error;
}

static esp_err_t stream(httpd_req_t *request)
{
    remote_http_t *h=request->user_ctx;
    if (request->method==HTTP_GET) {
        /* WebSocket cannot set our HTTP marker. Its exact Host/Origin plus
         * the usual boot/token/browser proof in EVERY frame authorize it. */
        if (!allowed(request,false) ||
            httpd_req_get_hdr_value_str(request,"Origin",h->origin,sizeof(h->origin))!=ESP_OK ||
            !remote_http_origin(h->host,h->origin)) return ESP_FAIL;
        return ESP_OK;
    }
    httpd_ws_frame_t frame={0};
    esp_err_t err=httpd_ws_recv_frame(request,&frame,0);
    if (err!=ESP_OK) return err;
    if (frame.type==HTTPD_WS_TYPE_CLOSE) return ESP_FAIL;
    if (frame.type!=HTTPD_WS_TYPE_TEXT || !frame.final || !frame.len ||
        frame.len>=sizeof(h->body)) return ESP_FAIL;
    frame.payload=(uint8_t *)h->body;
    err=httpd_ws_recv_frame(request,&frame,sizeof(h->body)-1U);
    if (err!=ESP_OK) return err;
    (void)remote_dispatch_stream(h->owner,h->body,frame.len,h->response,sizeof(h->response));
    memset(h->body,0,sizeof(h->body));
    frame=(httpd_ws_frame_t){.type=HTTPD_WS_TYPE_TEXT,.final=true,
        .payload=(uint8_t *)h->response,.len=strlen(h->response)};
    err=httpd_ws_send_frame(request,&frame);
    memset(h->response,0,sizeof(h->response));
    return err;
}
bool remote_http_start(struct app_remote *s)
{
    remote_http_t *h = calloc(1, sizeof(*h));
    if (!h) return false;
    h->owner = s;
    /* Infrequent lifecycle call on the 4KiB service stack; config is about 220B. */
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.server_port = APP_REMOTE_PORT; config.ctrl_port = 32771;
    config.task_priority = 2; config.stack_size = 6144;
    config.max_open_sockets = 4; config.max_uri_handlers = 4;
#if CONFIG_ESP_WIFI_CSI_ENABLED
    ++config.max_uri_handlers;
#endif
    config.lru_purge_enable = true; config.recv_wait_timeout = 1; config.send_wait_timeout = 1;
    if (httpd_start(&h->server, &config) != ESP_OK) { free(h); return false; }
    const httpd_uri_t get = {.uri="/", .method=HTTP_GET, .handler=page, .user_ctx=h};
    const httpd_uri_t post = {.uri="/api", .method=HTTP_POST, .handler=api, .user_ctx=h};
    const httpd_uri_t photo = {.uri="/photo", .method=HTTP_POST, .handler=api, .user_ctx=h};
    const httpd_uri_t control = {.uri="/control",.method=HTTP_GET,.handler=stream,
        .user_ctx=h,.is_websocket=true};
#if CONFIG_ESP_WIFI_CSI_ENABLED
    const httpd_uri_t csi = {.uri="/csi", .method=HTTP_POST, .handler=api, .user_ctx=h};
#endif
    if (httpd_register_uri_handler(h->server, &get) != ESP_OK ||
        httpd_register_uri_handler(h->server, &post) != ESP_OK ||
        httpd_register_uri_handler(h->server, &control) != ESP_OK ||
#if CONFIG_ESP_WIFI_CSI_ENABLED
        httpd_register_uri_handler(h->server, &csi) != ESP_OK ||
#endif
        httpd_register_uri_handler(h->server, &photo) != ESP_OK) {
        if (httpd_stop(h->server) == ESP_OK) free(h);
        else s->http = h; /* Retain ownership so the service can retry teardown. */
        return false;
    }
    s->http = h;
    return true;
}
bool remote_http_stop(struct app_remote *s)
{
    if (!s->http) return true;
    if (httpd_stop(s->http->server) != ESP_OK) return false;
    free(s->http); s->http = NULL;
    return true;
}
