// SPDX-License-Identifier: Apache-2.0
#include "app_connection_view.h"
#include "bundle_gsp.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
struct app_connection_view {
    esp_gsp_handle_t ui;
    app_network_handle_t network;
    app_xiaozhi_handle_t session;
    app_network_snapshot_t net;
    app_xiaozhi_snapshot_t chat;
    char line1[80],line2[80],line3[80],line4[80],note[80];
    char previous[440];
    char current[440];
};
esp_gsp_err_t app_connection_view_create(esp_gsp_handle_t ui,app_network_handle_t net,
    app_xiaozhi_handle_t chat,app_connection_view_handle_t *out)
{
    if (!ui || !out || *out) return ESP_GSP_ERR_INVALID_ARG;
    struct app_connection_view *s=calloc(1,sizeof(*s));
    if (!s) return ESP_GSP_ERR_NO_MEM;
    s->ui=ui; s->network=net; s->session=chat; *out=s; return ESP_GSP_OK;
}
esp_gsp_err_t app_connection_view_tick(app_connection_view_handle_t s,bool visible)
{
    if (!s) return ESP_GSP_OK;
    if (s->network) (void)app_network_read(s->network,&s->net);
    if (s->session) (void)app_xiaozhi_read(s->session,&s->chat);
    esp_gsp_err_t error=ESP_GSP_OK;
    if (!visible) return error;
    const char *title="CONNECT WIFI";
    snprintf(s->line1,sizeof(s->line1),"Tap Wi-Fi setup below");
    snprintf(s->line2,sizeof(s->line2),"Join AirBoat on your phone");
    snprintf(s->line3,sizeof(s->line3),"Open 192.168.4.1");
    snprintf(s->line4,sizeof(s->line4),"Then bind at xiaozhi.me");
    snprintf(s->note,sizeof(s->note),"NETWORK / REGISTRATION / HELLO");
    if (s->net.setup_open) {
        title="JOIN AIRBOAT WIFI";
        snprintf(s->line1,sizeof(s->line1),"Wi-Fi / %s",s->net.setup_ssid);
        snprintf(s->line2,sizeof(s->line2),"Key / %s",s->net.setup_password);
        snprintf(s->line3,sizeof(s->line3),"Open http://192.168.4.1");
        snprintf(s->line4,sizeof(s->line4),"Choose your home Wi-Fi there");
        snprintf(s->note,sizeof(s->note),"Setup closes after connection");
    } else if (s->net.state==APP_NETWORK_CONNECTING || s->net.state==APP_NETWORK_RETRY) {
        title="CONNECTING WIFI";
        snprintf(s->line1,sizeof(s->line1),"Attempt / %lu",(unsigned long)s->net.attempts);
        snprintf(s->line2,sizeof(s->line2),"Keep USB connected");
        snprintf(s->line3,sizeof(s->line3),"Wi-Fi setup to edit network");
        s->line4[0]='\0';
    } else if (s->net.online) {
        title=s->net.clock_ready ? "REGISTERING" : "SYNCING CLOCK";
        snprintf(s->line1,sizeof(s->line1),"Wi-Fi connected / %s",s->net.ip);
        snprintf(s->line2,sizeof(s->line2),"Wi-Fi connected");
        snprintf(s->line3,sizeof(s->line3),"Waiting for Xiaozhi service"); s->line4[0]='\0';
        if (s->chat.state==APP_XIAOZHI_BINDING) {
            title="BIND YOUR DEVICE";
            snprintf(s->line1,sizeof(s->line1),"Code / %s",s->chat.activation_code[0] ? s->chat.activation_code : "WAITING");
            snprintf(s->line2,sizeof(s->line2),"Open xiaozhi.me on your phone");
            snprintf(s->line3,sizeof(s->line3),"Console / Add device / enter code");
            snprintf(s->line4,sizeof(s->line4),"This page updates automatically");
        } else if (s->chat.state==APP_XIAOZHI_READY || s->chat.state==APP_XIAOZHI_CHECKED) {
            title="LINK READY";
            snprintf(s->line2,sizeof(s->line2),"Xiaozhi / %s",s->chat.websocket ? "WebSocket" : "MQTT + UDP");
            snprintf(s->line3,sizeof(s->line3),"Ready for conversation");
            if (s->chat.link_checks) {
                title="HELLO VERIFIED";
                snprintf(s->line3,sizeof(s->line3),"Opus / %lu Hz / %lu ms / mono",
                         (unsigned long)s->chat.sample_rate,(unsigned long)s->chat.frame_ms);
                snprintf(s->line4,sizeof(s->line4),"Passed / %lu",(unsigned long)s->chat.link_checks);
            }
            snprintf(s->note,sizeof(s->note),"HOME / TAP TO TALK");
        } else if (s->chat.state==APP_XIAOZHI_STANDBY) {
            title="READY / ON DEMAND";
            snprintf(s->line2,sizeof(s->line2),"Wi-Fi ready / device linked");
            snprintf(s->line3,sizeof(s->line3),"Wake or tap to connect Xiaozhi");
            snprintf(s->line4,sizeof(s->line4),"Last hello / %lu",(unsigned long)s->chat.link_checks);
            snprintf(s->note,sizeof(s->note),"HOME / TAP TO TALK");
        } else if (s->chat.state==APP_XIAOZHI_CHECKING) {
            title="CHECKING HELLO";
            snprintf(s->line3,sizeof(s->line3),"Checking voice connection");
        } else if (s->chat.state==APP_XIAOZHI_RETRY) {
            title="RECONNECTING";
            snprintf(s->line3,sizeof(s->line3),"Connecting to Xiaozhi");
            snprintf(s->line4,sizeof(s->line4),"Status / %ld",(long)s->chat.error);
        } else if (s->chat.state==APP_XIAOZHI_ERROR) {
            title="SESSION STATUS";
            snprintf(s->line3,sizeof(s->line3),"Status / %ld",(long)s->chat.error);
            snprintf(s->line4,sizeof(s->line4),"Tap reconnect to try again");
        }
    }
    if (s->chat.state==APP_XIAOZHI_STOPPED) {
        title="SESSION STOPPED";
        snprintf(s->line3,sizeof(s->line3),"Tap RECONNECT when ready");
    }
    if (s->net.state==APP_NETWORK_ERROR) {
        title="NETWORK STATUS";
        snprintf(s->line1,sizeof(s->line1),"Status / %ld",(long)s->net.error);
    }
    snprintf(s->current,sizeof(s->current),"%s|%s|%s|%s|%s|%s",title,s->line1,s->line2,s->line3,s->line4,s->note);
    if (strcmp(s->previous,s->current)==0) return ESP_GSP_OK;
#define UPDATE(field,text) do { error=gsp_airboat_##field##_set_text(s->ui,text); if (error!=ESP_GSP_OK) return error; } while (0)
    UPDATE(link_title,title); UPDATE(link_line1,s->line1); UPDATE(link_line2,s->line2);
    UPDATE(link_line3,s->line3); UPDATE(link_line4,s->line4);
#undef UPDATE
    memcpy(s->previous,s->current,sizeof(s->previous));
    return ESP_GSP_OK;
}
void app_connection_view_action(app_connection_view_handle_t s,unsigned action)
{
    if (!s) return;
    if (action==0U && s->network) (void)app_network_post(s->network,APP_NETWORK_CONFIGURE);
    if (s->session && action>0U && action<4U) (void)app_xiaozhi_post(s->session,
        action==1U ? APP_XIAOZHI_CHECK_LINK : action==2U ? APP_XIAOZHI_RECONNECT : APP_XIAOZHI_STOP);
}
void app_connection_view_read(app_connection_view_handle_t s,app_network_snapshot_t *net,app_xiaozhi_snapshot_t *chat)
{
    if (s) { *net=s->net; *chat=s->chat; }
}
void app_connection_view_destroy(app_connection_view_handle_t *s) { if (s) { free(*s); *s=NULL; } }
