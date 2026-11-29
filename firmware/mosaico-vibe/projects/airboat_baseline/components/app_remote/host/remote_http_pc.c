// SPDX-License-Identifier: Apache-2.0
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include "remote_internal.h"
#include "remote_http_address.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

/* Loopback transport for the same protocol/service/real Windows motor worker. */
struct remote_http {
    struct app_remote *owner;
    SOCKET listener;
    HANDLE thread;
    volatile LONG stopping;
    bool logged_destination;
    char *html;
    size_t html_bytes;
    uint8_t chunk[REMOTE_PHOTO_CHUNK];
    char request[2048], response[REMOTE_RESPONSE_BYTES], headers[512], host[64], origin[72];
};
static bool send_all(SOCKET socket, const char *text, size_t bytes)
{
    while (bytes) {
        const int n = send(socket, text, (int)bytes, 0);
        if (n <= 0) return false;
        text += n; bytes -= (unsigned)n;
    }
    return true;
}
static bool header(const char *request, const char *key, char *out, size_t capacity)
{
    const size_t key_bytes = strlen(key);
    const char *p = strstr(request, "\r\n");
    bool found = false;
    while (p && p[2] && p[2] != '\r') {
        p += 2;
        const char *end = strstr(p, "\r\n");
        if (!end) return false;
        if ((size_t)(end-p) > key_bytes && !_strnicmp(p, key, key_bytes) && p[key_bytes] == ':') {
            if (found) return false;
            const char *value = p+key_bytes+1;
            while (value < end && *value == ' ') ++value;
            if ((size_t)(end-value) >= capacity) return false;
            memcpy(out, value, (size_t)(end-value)); out[end-value] = 0;
            found = true;
        }
        p = end;
    }
    return found;
}
static void serve(remote_http_t *h, SOCKET socket)
{
    struct sockaddr_storage local = {0};
    int local_bytes = sizeof(local);
    if (getsockname(socket, (struct sockaddr *)&local, &local_bytes) ||
        !remote_http_local_ipv4_matches((struct sockaddr *)&local, (size_t)local_bytes,
            htonl(INADDR_LOOPBACK))) return;
    if (!h->logged_destination) {
        fprintf(stderr, "remote HTTP accepted loopback: family=%d\n", local.ss_family);
        h->logged_destination = true;
    }
    size_t received = 0;
    const char *split = NULL;
    while (received+1 < sizeof(h->request)) {
        const int n = recv(socket, h->request+received, (int)(sizeof(h->request)-received-1), 0);
        if (n <= 0) return;
        received += (unsigned)n; h->request[received] = 0;
        if ((split = strstr(h->request, "\r\n\r\n"))) break;
    }
    if (!split) return;
    const bool photo = !strncmp(h->request, "POST /photo HTTP/1.1\r\n", 22);
    const bool post = photo || !strncmp(h->request, "POST /api HTTP/1.1\r\n", 20);
    const bool get = !strncmp(h->request, "GET / HTTP/1.1\r\n", 16);
    char marker[4], size_text[12];
    size_t frame_length = 0;
    const size_t offset = (size_t)(split+4-h->request);
    if (post && header(h->request, "Content-Length", size_text, sizeof(size_text))) {
        char *end;
        const unsigned long length = strtoul(size_text, &end, 10);
        if (*size_text && !*end && length && length+offset < sizeof(h->request)) {
            while (received < offset+length) {
                const int n = recv(socket, h->request+received, (int)(offset+length-received), 0);
                if (n <= 0) return;
                received += (unsigned)n;
            }
            frame_length = length;
        }
    }
    int code = 403;
    const char *body = "{\"error\":\"origin\"}";
    size_t bytes = strlen(body);
    remote_os_lock(h->owner->os);
    const bool active = h->owner->desired && h->owner->connected;
    remote_os_unlock(h->owner->os);
    char transfer[32];
    if (active && !header(h->request, "Transfer-Encoding", transfer, sizeof(transfer)) &&
        header(h->request, "Host", h->host, sizeof(h->host)) &&
        !strcmp(h->host, "127.0.0.1:8080") && (get ||
        (post && header(h->request, "Origin", h->origin, sizeof(h->origin)) &&
         remote_http_origin(h->host, h->origin) && header(h->request, "X-AirBoat-Control", marker, sizeof(marker)) &&
         !strcmp(marker, "1")))) {
        if (get) { code = 200; body = h->html; bytes = h->html_bytes; }
        else {
            code = 400;
            if (frame_length && frame_length < REMOTE_REQUEST_BYTES) {
                if (photo) {
                    code = remote_dispatch_photo(h->owner, h->request+offset, frame_length, h->chunk, &bytes);
                    body = (const char *)h->chunk;
                } else {
                    char stream_marker[4];
                    const bool stream=header(h->request,"X-AirBoat-Stream",stream_marker,sizeof(stream_marker)) &&
                        !strcmp(stream_marker,"1"); /* Loopback-only WebSocket test bridge. */
                    code = stream ? remote_dispatch_stream(h->owner,h->request+offset,frame_length,h->response,sizeof(h->response)) :
                        remote_dispatch(h->owner, h->request+offset, frame_length, h->response, sizeof(h->response));
                    body = h->response; bytes = strlen(body);
                }
            }
        }
    }
    const int count = snprintf(h->headers, sizeof(h->headers),
        "HTTP/1.1 %d %s\r\nContent-Type: %s; charset=utf-8\r\nContent-Length: %zu\r\n"
        "Connection: close\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\n"
        "Referrer-Policy: no-referrer\r\nContent-Security-Policy: default-src 'none'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; connect-src 'self'; img-src data: blob:; frame-ancestors 'none'; form-action 'none'\r\n\r\n",
        code, code == 200 ? "OK" : "Request rejected", get ? "text/html" :
            photo ? "application/octet-stream" : "application/json", bytes);
    if (count > 0 && (size_t)count < sizeof(h->headers) && send_all(socket, h->headers, (unsigned)count))
        (void)send_all(socket, body, bytes);
    memset(h->request, 0, sizeof(h->request)); memset(h->response, 0, sizeof(h->response));
    memset(h->chunk, 0, sizeof(h->chunk));
}
static DWORD WINAPI run(void *context)
{
    remote_http_t *h = context;
    while (!InterlockedCompareExchange(&h->stopping, 0, 0)) {
        fd_set reads; FD_ZERO(&reads); FD_SET(h->listener, &reads);
        struct timeval timeout = {0, 20000};
        if (select(0, &reads, NULL, NULL, &timeout) <= 0) continue;
        SOCKET socket = accept(h->listener, NULL, NULL);
        if (socket == INVALID_SOCKET) continue;
        DWORD milliseconds = 500;
        setsockopt(socket, SOL_SOCKET, SO_RCVTIMEO, (const char *)&milliseconds, sizeof(milliseconds));
        setsockopt(socket, SOL_SOCKET, SO_SNDTIMEO, (const char *)&milliseconds, sizeof(milliseconds));
        serve(h, socket); shutdown(socket, SD_BOTH); closesocket(socket);
    }
    return 0;
}
bool remote_http_start(struct app_remote *s)
{
    remote_http_t *h = calloc(1, sizeof(*h));
    if (!h) return false;
    h->owner = s; h->listener = INVALID_SOCKET;
    const char *source = __FILE__, *base = strrchr(source, '/'), *back = strrchr(source, '\\');
    if (back && (!base || back > base)) base = back;
    if (!base) { free(h); return false; }
    snprintf(h->request, sizeof(h->request), "%.*s/../remote.html", (int)(base-source), source);
    FILE *file = fopen(h->request, "rb");
    if (!file) { free(h); return false; }
    fseek(file, 0, SEEK_END); const long length = ftell(file); rewind(file);
    if (length > 0 && length < 131072) h->html = malloc((size_t)length+1);
    const bool loaded = h->html && fread(h->html, 1, (size_t)length, file) == (size_t)length;
    fclose(file);
    if (!loaded) { free(h->html); free(h); return false; }
    h->html[length] = 0; h->html_bytes = (size_t)length;
    /* WSADATA (~400B) is startup-only on this 4KiB service stack. */
    WSADATA data;
    if (WSAStartup(MAKEWORD(2,2), &data)) { free(h->html); free(h); return false; }
    /* Match IDF's dual-stack representation, while binding only loopback. */
    h->listener = socket(AF_INET6, SOCK_STREAM, IPPROTO_TCP);
    const DWORD ipv6_only = 0;
    struct sockaddr_in6 address = {.sin6_family=AF_INET6, .sin6_port=htons(APP_REMOTE_PORT)};
    const unsigned char mapped_loopback[16] = {0,0,0,0,0,0,0,0,0,0,255,255,127,0,0,1};
    memcpy(&address.sin6_addr, mapped_loopback, sizeof(mapped_loopback));
    if (h->listener == INVALID_SOCKET ||
        setsockopt(h->listener, IPPROTO_IPV6, IPV6_V6ONLY, (const char *)&ipv6_only, sizeof(ipv6_only)) ||
        bind(h->listener, (struct sockaddr *)&address, sizeof(address)) ||
        listen(h->listener, 4)) {
        if (h->listener != INVALID_SOCKET) closesocket(h->listener);
        WSACleanup(); free(h->html); free(h); return false;
    }
    h->thread = CreateThread(NULL, 0, run, h, 0, NULL);
    if (!h->thread) { closesocket(h->listener); WSACleanup(); free(h->html); free(h); return false; }
    s->http = h; return true;
}
bool remote_http_stop(struct app_remote *s)
{
    remote_http_t *h = s->http;
    if (!h) return true;
    InterlockedExchange(&h->stopping, 1);
    if (WaitForSingleObject(h->thread, 2000) != WAIT_OBJECT_0) return false;
    CloseHandle(h->thread); closesocket(h->listener); WSACleanup();
    free(h->html); free(h); s->http = NULL; return true;
}
