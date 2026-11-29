// SPDX-License-Identifier: Apache-2.0
#include "network_internal.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void network_csi_init(struct app_network *);
void network_csi_radio_started(struct app_network *);
void network_csi_tick(struct app_network *);
void network_csi_interrupt(struct app_network *,const char *);
void network_csi_dispose(struct app_network *);

static wifi_csi_config_t config;
static wifi_csi_cb_t driver_cb;
static void *driver_context;
static bool enabled, no_psram, bad_readback, cannot_stop;
static bool moving, armed;
static uint32_t now=100;
static uint8_t bssid[]={0x02,1,2,3,4,5};
static const char boot[]="0123456789abcdef0123456789abcdef";

SemaphoreHandle_t xSemaphoreCreateMutex(void) { return calloc(1,sizeof(bool)); }
int xSemaphoreTake(SemaphoreHandle_t sem, unsigned timeout)
{
    (void)timeout; assert(!*sem); *sem=true; return pdTRUE;
}
void xSemaphoreGive(SemaphoreHandle_t sem) { assert(*sem); *sem=false; }
void vSemaphoreDelete(SemaphoreHandle_t sem) { assert(!*sem); free(sem); }
void vTaskDelay(unsigned ticks) { (void)ticks; assert(false); }
void *heap_caps_malloc(size_t n, unsigned caps) { return (no_psram && (caps&MALLOC_CAP_SPIRAM)) ? NULL : malloc(n); }
size_t heap_caps_get_free_size(unsigned caps) { (void)caps; return 100000; }
const char *esp_err_to_name(int err) { (void)err; return "fake driver error"; }
const esp_app_desc_t *esp_app_get_description(void)
{
    static const esp_app_desc_t info={.version="test",.idf_ver="test"};
    return &info;
}
esp_err_t esp_wifi_set_csi_rx_cb(wifi_csi_cb_t cb, void *context)
{
    driver_cb=cb; driver_context=context; return ESP_OK;
}
esp_err_t esp_wifi_set_csi_config(const wifi_csi_config_t *cfg) { config=*cfg; return ESP_OK; }
esp_err_t esp_wifi_get_csi_config(wifi_csi_config_t *cfg)
{
    /* Model the S31 MAC getter, separately from the PHY config accepted by set. */
    assert(config.lltf_bit_mode==1);
    *cfg=config;
    cfg->lltf_bit_mode=cfg->val_scale_cfg=0;
    if (bad_readback) cfg->acquire_csi_ht20=true;
    return ESP_OK;
}
esp_err_t esp_wifi_set_csi(bool en)
{
    if (!en && cannot_stop) return ESP_ERR_INVALID_STATE;
    enabled=en; return ESP_OK;
}
uint32_t network_now_ms(void) { return now; }
int64_t esp_timer_get_time(void) { return (int64_t)now*1000; }
static bool observe(app_network_csi_evidence_t *out)
{
    *out=(app_network_csi_evidence_t){.at_us=(uint64_t)esp_timer_get_time(),.still=!moving,.propulsion_prepared=armed};
    return true;
}
static app_network_csi_status_t read_status(struct app_network *s)
{
    app_network_csi_status_t v;
    assert(app_network_csi_request(s,APP_NETWORK_CSI_READ,0,0,&v)); return v;
}
static void action(struct app_network *s, app_network_csi_action_t op, uint32_t run, unsigned value)
{
    app_network_csi_status_t v;
    assert(app_network_csi_request(s,op,run,value,&v)); network_csi_tick(s);
}
static void packet(wifi_csi_cb_t cb, void *context)
{
    int8_t payload[512]={0,1,-1,127};
    wifi_csi_info_t info={.buf=payload,.len=sizeof(payload),.first_word_invalid=true};
    memcpy(info.mac,bssid,sizeof(bssid));
    info.rx_ctrl.channel=6; info.rx_ctrl.timestamp=(uint32_t)esp_timer_get_time();
    cb(context,&info);
}
static void export_capture(struct app_network *s, uint32_t run, FILE *f)
{
    char chunk[4096];
    const uint32_t count=read_status(s).count;
    for (uint32_t i=0;i<count+2;i+=2) {
        const size_t n=app_network_csi_chunk(s,run,i,boot,chunk,sizeof(chunk));
        assert(n && n<sizeof(chunk) && chunk[n-1]=='\n');
        if (f) assert(fwrite(chunk,1,n,f)==n);
    }
    assert(!app_network_csi_chunk(s,run,count+2,boot,chunk,sizeof(chunk)));
    assert(!app_network_csi_chunk(s,run+1,0,boot,chunk,sizeof(chunk)));
}
int main(int argc, char **argv)
{
    struct app_network s={0};
    s.snapshot.online=s.snapshot.link.valid=true;
    s.snapshot.simulated=true;
    s.snapshot.link.generation=1; s.snapshot.link.channel=6;
    memcpy(s.snapshot.link.bssid,bssid,sizeof(bssid));
    network_csi_init(&s);
    enabled=true;
    network_csi_radio_started(&s);
    app_network_csi_bind(&s,observe);
    network_csi_tick(&s);
    assert(read_status(&s).state==APP_NETWORK_CSI_IDLE && !driver_cb && !enabled);
    no_psram=true;
    action(&s,APP_NETWORK_CSI_START,0,15);
    assert(read_status(&s).state==APP_NETWORK_CSI_FAILED && !driver_cb && !enabled);
    no_psram=false; bad_readback=true;
    action(&s,APP_NETWORK_CSI_START,0,15);
    assert(read_status(&s).state==APP_NETWORK_CSI_FAILED && !driver_cb && !enabled);
    bad_readback=false;
    action(&s,APP_NETWORK_CSI_START,0,15);
    assert(read_status(&s).state==APP_NETWORK_CSI_ACTIVE && driver_cb && enabled);
    wifi_csi_cb_t old=driver_cb; void *old_context=driver_context;
    network_csi_tick(&s);
    now+=600;
    action(&s,APP_NETWORK_CSI_MARK,1,1);
    packet(driver_cb,driver_context);
    now+=50; moving=true;
    action(&s,APP_NETWORK_CSI_MARK,1,3);
    packet(driver_cb,driver_context);
    now+=2600; moving=false;
    network_csi_tick(&s);
    assert(read_status(&s).label==0);
    packet(driver_cb,driver_context);
    cannot_stop=true;
    action(&s,APP_NETWORK_CSI_STOP,1,0);
    assert(read_status(&s).state==APP_NETWORK_CSI_STOPPING && !driver_cb);
    packet(old,old_context);
    cannot_stop=false; network_csi_tick(&s);
    assert(read_status(&s).state==APP_NETWORK_CSI_FROZEN && read_status(&s).count==3 && !enabled);
    FILE *f=argc>1 ? fopen(argv[1],"wb") : NULL;
    assert(argc<=1 || f);
    export_capture(&s,1,f);
    if (f) fclose(f);

    s.snapshot.link.read_ms=now;
    action(&s,APP_NETWORK_CSI_START,1,25);
    packet(old,old_context); /* Prior driver registration must not enter run 2. */
    packet(driver_cb,driver_context);
    s.snapshot.link.generation++;
    network_csi_tick(&s);
    assert(!strcmp(read_status(&s).reason,"source-changed") && read_status(&s).count==1 && !enabled);
    export_capture(&s,2,NULL);
    network_csi_interrupt(&s,"disconnect");
    network_csi_tick(&s);
    assert(read_status(&s).run==2 && !enabled);
    action(&s,APP_NETWORK_CSI_START,2,15);
    for (unsigned i=0;i<32;i++) {
        for (unsigned j=0;j<32;j++) packet(driver_cb,driver_context);
        now+=50; network_csi_tick(&s);
    }
    assert(read_status(&s).count==1024 && !strcmp(read_status(&s).reason,"buffer-full") && !enabled);
    export_capture(&s,3,NULL);
    s.snapshot.link.read_ms=now;
    action(&s,APP_NETWORK_CSI_START,3,15);
    now+=15000; network_csi_tick(&s);
    assert(!strcmp(read_status(&s).reason,"time-limit") && read_status(&s).count==0);
    export_capture(&s,4,NULL);
    s.snapshot.link.read_ms=now; armed=true;
    action(&s,APP_NETWORK_CSI_START,4,15);
    assert(read_status(&s).run==4 && read_status(&s).exportable && !enabled);
    network_csi_dispose(&s);
    packet(old,old_context);
    puts("CSI owner: default off, fail-soft, label expiry, manual/source/full/timeout stops, late callback, run/cursor fences passed");
}
