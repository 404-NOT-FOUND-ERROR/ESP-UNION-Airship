// SPDX-License-Identifier: Apache-2.0
#include "network_internal.h"
#include "cJSON.h"
#include "esp_log.h"
#include "lwip/sockets.h"
#include "lwip/inet.h"
#include <stdlib.h>
#include <string.h>

extern const char portal_html_start[] asm("_binary_portal_html_start");
extern const char portal_html_end[] asm("_binary_portal_html_end");

/* The HTTP server listens on all netifs; setup pages accept connections through
 * the AP address only. The per-session nonce is immutable until httpd_stop joins. */
static bool local_setup(httpd_req_t *request)
{
    struct app_network *s=request->user_ctx;
    struct sockaddr_storage local={0};
    esp_netif_ip_info_t ap;
    socklen_t size=sizeof(local);
    if (!atomic_load(&s->accepting) || getsockname(httpd_req_to_sockfd(request),
        (struct sockaddr *)&local,&size)!=0 || esp_netif_get_ip_info(s->ap,&ap)!=ESP_OK) return false;
    const uint8_t *expected=(const uint8_t *)&ap.ip.addr;
    bool allowed=false;
    if (local.ss_family==AF_INET && size>=sizeof(struct sockaddr_in)) {
        const struct sockaddr_in *ipv4=(const struct sockaddr_in *)&local;
        allowed=network_setup_address_matches((const uint8_t *)&ipv4->sin_addr,4U,expected);
    }
#if CONFIG_LWIP_IPV6
    else if (local.ss_family==AF_INET6 && size>=sizeof(struct sockaddr_in6)) {
        const struct sockaddr_in6 *ipv6=(const struct sockaddr_in6 *)&local;
        allowed=network_setup_address_matches((const uint8_t *)&ipv6->sin6_addr,16U,expected);
    }
#endif
    if (allowed) atomic_store(&s->setup_activity_ms,network_now_ms());
    else ESP_LOGW("app_network","setup address rejected: family=%u bytes=%u",
                  (unsigned)local.ss_family,(unsigned)size);
    return allowed;
}
static esp_err_t page(httpd_req_t *request)
{
    if (!local_setup(request)) return httpd_resp_send_err(request,HTTPD_403_FORBIDDEN,"Open the AirBoat setup Wi-Fi");
    struct app_network *s=request->user_ctx;
    const char *marker="__AIRBOAT_NONCE__";
    const char *split=strstr(portal_html_start,marker);
    if (!split) return ESP_FAIL;
    httpd_resp_set_type(request,"text/html; charset=utf-8");
    httpd_resp_set_hdr(request,"Cache-Control","no-store");
    httpd_resp_set_hdr(request,"X-Content-Type-Options","nosniff");
    httpd_resp_set_hdr(request,"Content-Security-Policy","default-src 'self'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; frame-ancestors 'none'");
    esp_err_t error=httpd_resp_send_chunk(request,portal_html_start,split-portal_html_start);
    if (error==ESP_OK) error=httpd_resp_send_chunk(request,s->nonce,strlen(s->nonce));
    split+=strlen(marker);
    if (error==ESP_OK) error=httpd_resp_send_chunk(request,split,(portal_html_end-split)-1);
    if (error==ESP_OK) error=httpd_resp_send_chunk(request,NULL,0);
    if (error==ESP_OK) ESP_LOGI("app_network","setup page delivered");
    return error;
}
static bool valid_nonce(httpd_req_t *request)
{
    const struct app_network *s=request->user_ctx;
    char nonce[33];
    return httpd_req_get_hdr_value_str(request,"X-AirBoat-Setup",nonce,sizeof(nonce))==ESP_OK &&
           strcmp(nonce,s->nonce)==0;
}
static esp_err_t send_json(httpd_req_t *request,cJSON *body)
{
    if (!body) return httpd_resp_send_err(request,HTTPD_500_INTERNAL_SERVER_ERROR,"Try again");
    char *text=cJSON_PrintUnformatted(body);
    cJSON_Delete(body);
    if (!text) return httpd_resp_send_err(request,HTTPD_500_INTERNAL_SERVER_ERROR,"Try again");
    httpd_resp_set_type(request,"application/json");
    httpd_resp_set_hdr(request,"Cache-Control","no-store");
    const esp_err_t error=httpd_resp_sendstr(request,text);
    cJSON_free(text);
    return error;
}
static esp_err_t scan_start(httpd_req_t *request)
{
    if (!local_setup(request) || !valid_nonce(request))
        return httpd_resp_send_err(request,HTTPD_403_FORBIDDEN,"Reload setup page");
    struct app_network *s=request->user_ctx;
    atomic_store(&s->scan_requested,true);
    httpd_resp_set_type(request,"application/json");
    httpd_resp_set_hdr(request,"Cache-Control","no-store");
    return httpd_resp_sendstr(request,"{\"accepted\":true}");
}
static esp_err_t scan_list(httpd_req_t *request)
{
    if (!local_setup(request)) return httpd_resp_send_err(request,HTTPD_403_FORBIDDEN,"Setup closed");
    struct app_network *s=request->user_ctx;
    network_scan_result_t *scan=calloc(1,sizeof(*scan));
    if (!scan) return httpd_resp_send_err(request,HTTPD_500_INTERNAL_SERVER_ERROR,"Try again");
    network_scan_read(s,scan);
    cJSON *body=cJSON_CreateObject();
    cJSON *items=body ? cJSON_AddArrayToObject(body,"networks") : NULL;
    bool ok=items && cJSON_AddBoolToObject(body,"scanning",scan->running || atomic_load(&s->scan_requested)) &&
        cJSON_AddNumberToObject(body,"generation",scan->generation) &&
        cJSON_AddNumberToObject(body,"error",scan->error);
    for (size_t i=0; ok && i<scan->count; ++i) {
        const network_access_point_t *ap=&scan->items[i];
        cJSON *item=cJSON_CreateObject();
        if (!item) { ok=false; break; }
        if (!cJSON_AddItemToArray(items,item)) { cJSON_Delete(item); ok=false; break; }
        ok=cJSON_AddStringToObject(item,"ssid",ap->ssid) &&
            cJSON_AddNumberToObject(item,"rssi",ap->rssi) &&
            cJSON_AddBoolToObject(item,"secure",ap->secure) && cJSON_AddBoolToObject(item,"supported",ap->supported);
    }
    free(scan);
    if (!ok) { cJSON_Delete(body); body=NULL; }
    return send_json(request,body);
}
static esp_err_t status(httpd_req_t *request)
{
    if (!local_setup(request)) return httpd_resp_send_err(request,HTTPD_403_FORBIDDEN,"Setup closed");
    app_network_snapshot_t snapshot;
    _Static_assert(sizeof(snapshot)<=128U,"HTTP snapshot stack budget");
    if (app_network_read(request->user_ctx,&snapshot)!=APP_NETWORK_OK) return ESP_FAIL;
    cJSON *body=cJSON_CreateObject();
    if (body && (!cJSON_AddNumberToObject(body,"state",snapshot.state) ||
        !cJSON_AddBoolToObject(body,"online",snapshot.online) ||
        !cJSON_AddBoolToObject(body,"saved",snapshot.saved) ||
        !cJSON_AddNumberToObject(body,"error",snapshot.error) ||
        !cJSON_AddNumberToObject(body,"attempts",snapshot.attempts))) {
        cJSON_Delete(body); body=NULL;
    }
    return send_json(request,body);
}
typedef struct {
    network_credentials_t credentials;
    char body[512];
} portal_request_t;
static esp_err_t configure(httpd_req_t *request)
{
    if (!local_setup(request)) return httpd_resp_send_err(request,HTTPD_403_FORBIDDEN,"Setup closed");
    struct app_network *s=request->user_ctx;
    if (request->content_len<=0 || request->content_len>=512)
        return httpd_resp_send_err(request,HTTPD_400_BAD_REQUEST,"Invalid form size");
    portal_request_t *form=calloc(1,sizeof(*form));
    if (!form) return httpd_resp_send_err(request,HTTPD_500_INTERNAL_SERVER_ERROR,"Try again");
    esp_err_t result=ESP_OK;
    cJSON *json=NULL;
    const char *failure=NULL;
    if (!valid_nonce(request)) { failure="Reload setup page"; goto done; }
    size_t received=0;
    while (received<(size_t)request->content_len) {
        const int count=httpd_req_recv(request,form->body+received,request->content_len-received);
        if (count<=0) { failure="Form timed out; send again"; goto done; }
        received+=(size_t)count;
    }
    json=cJSON_ParseWithLength(form->body,received+1U);
    const cJSON *ssid=cJSON_GetObjectItemCaseSensitive(json,"ssid");
    const cJSON *password=cJSON_GetObjectItemCaseSensitive(json,"password");
    if (!cJSON_IsString(ssid) || !cJSON_IsString(password) ||
        strlen(ssid->valuestring)>NETWORK_SSID_BYTES || strlen(password->valuestring)>NETWORK_PASSWORD_BYTES) {
        failure="Check Wi-Fi name and password"; goto done;
    }
    form->credentials.version=1;
    memcpy(form->credentials.ssid,ssid->valuestring,strlen(ssid->valuestring));
    memcpy(form->credentials.password,password->valuestring,strlen(password->valuestring));
    if (!network_credentials_valid(&form->credentials)) { failure="Use a valid Wi-Fi name and password"; goto done; }
    if (xQueueSend(s->credentials,&form->credentials,0)!=pdTRUE) { failure="Connecting; try again shortly"; goto done; }
    ESP_LOGI("app_network","setup credentials accepted");
done:
    if (failure) result=httpd_resp_send_err(request,HTTPD_400_BAD_REQUEST,failure);
    else {
        httpd_resp_set_type(request,"application/json");
        httpd_resp_set_hdr(request,"Cache-Control","no-store");
        result=httpd_resp_sendstr(request,"{\"accepted\":true}");
    }
    cJSON_Delete(json);
    memset(form,0,sizeof(*form)); free(form);
    return result;
}
esp_err_t network_portal_start(struct app_network *s)
{
    if (s->server) return ESP_OK;
    /* httpd_config_t is 220 bytes; this infrequent owner call has a 6 KiB stack. */
    httpd_config_t config=HTTPD_DEFAULT_CONFIG();
    config.stack_size=6144;
    config.max_open_sockets=2;
    config.lru_purge_enable=true;
    config.recv_wait_timeout=3;
    config.send_wait_timeout=3;
    esp_err_t error=httpd_start(&s->server,&config);
    if (error!=ESP_OK) return error;
    const httpd_uri_t get={.uri="/",.method=HTTP_GET,.handler=page,.user_ctx=s};
    const httpd_uri_t post={.uri="/configure",.method=HTTP_POST,.handler=configure,.user_ctx=s};
    const httpd_uri_t scan={.uri="/scan",.method=HTTP_POST,.handler=scan_start,.user_ctx=s};
    const httpd_uri_t list={.uri="/networks",.method=HTTP_GET,.handler=scan_list,.user_ctx=s};
    const httpd_uri_t state={.uri="/status",.method=HTTP_GET,.handler=status,.user_ctx=s};
    error=httpd_register_uri_handler(s->server,&get);
    if (error==ESP_OK) error=httpd_register_uri_handler(s->server,&post);
    if (error==ESP_OK) error=httpd_register_uri_handler(s->server,&scan);
    if (error==ESP_OK) error=httpd_register_uri_handler(s->server,&list);
    if (error==ESP_OK) error=httpd_register_uri_handler(s->server,&state);
    if (error!=ESP_OK) (void)network_portal_stop(s);
    return error;
}
esp_err_t network_portal_stop(struct app_network *s)
{
    if (!s->server) return ESP_OK;
    esp_err_t error=httpd_stop(s->server);
    if (error==ESP_OK) s->server=NULL;
    return error;
}
