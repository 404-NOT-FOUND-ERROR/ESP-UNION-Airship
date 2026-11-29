// SPDX-License-Identifier: Apache-2.0
#include "network_internal.h"
#if CONFIG_ESP_WIFI_CSI_ENABLED
#include "app_csi_s31.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#ifdef ESP_PLATFORM
#include "freertos/task.h"
#endif
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FRAME_LIMIT 1024U
#define LABEL_MS 2500U
#define STILL_MS 500U
static const char *TAG="desk_csi";

struct network_csi {
    SemaphoreHandle_t lock;
    app_csi_probe_t *probe;
    app_csi_frame_t *frames;
    app_csi_snapshot_t initial, final;
    app_csi_source_t source;
    app_network_csi_status_t view;
    app_network_csi_observe_t observe;
    uint32_t core_run, started, duration, label_ms, still_since, motion_epoch;
    uint64_t start_us;
    unsigned requested_label;
    bool want_stop, csi_on, registered, still, observed, simulated;
};

/* The opaque SDK context is a registration nonce, never an address. A late
 * callback cannot acquire a new registration or dereference freed storage. */
static atomic_uint admitted, callbacks;
static unsigned next_nonce; /* Single network owner, including across restarts. */
static struct network_csi *callback_owner;

static void received(void *context, wifi_csi_info_t *info)
{
    atomic_fetch_add(&callbacks,1U);
    if (context && (unsigned)(uintptr_t)context == atomic_load(&admitted)) {
        struct network_csi *c=callback_owner;
        (void)app_csi_s31_offer(c->probe,c->core_run,info,(uint64_t)esp_timer_get_time());
    }
    atomic_fetch_sub(&callbacks,1U);
}

static bool disable(struct network_csi *c)
{
    atomic_store(&admitted,0U);
    esp_err_t error=ESP_OK;
    if (c->csi_on) {
        const esp_err_t result=esp_wifi_set_csi(false);
        if (result==ESP_OK || result==ESP_ERR_WIFI_NOT_INIT || result==ESP_ERR_WIFI_NOT_STARTED)
            c->csi_on=false;
        else error=result;
    }
    if (c->registered) {
        const esp_err_t result=esp_wifi_set_csi_rx_cb(NULL,NULL);
        if (result==ESP_OK || result==ESP_ERR_WIFI_NOT_INIT || result==ESP_ERR_WIFI_NOT_STARTED)
            c->registered=false;
        else error=result;
    }
    if (error!=ESP_OK) c->view.error=error;
    return error==ESP_OK && !atomic_load(&callbacks);
}

static void stop(struct network_csi *c, const char *reason)
{
    if (c->view.state==APP_NETWORK_CSI_PENDING) {
        c->view.state=c->view.exportable ? APP_NETWORK_CSI_FROZEN : APP_NETWORK_CSI_IDLE;
        if (!c->view.exportable) c->view.reason=reason;
    } else if (c->view.state==APP_NETWORK_CSI_ACTIVE) {
        c->view.state=APP_NETWORK_CSI_STOPPING;
        c->view.reason=reason;
        c->view.remaining_ms=0;
    }
    c->requested_label=c->view.label=0;
    if (c->view.state==APP_NETWORK_CSI_STOPPING || c->registered || c->csi_on)
        (void)disable(c);
}

static void drain(struct network_csi *c)
{
    app_csi_frame_t frame;
    for (unsigned i=0;i<APP_CSI_QUEUE_CAPACITY;i++) {
        if (app_csi_probe_pop(c->probe,&frame)!=APP_CSI_FRAME) break;
        if (c->view.count<FRAME_LIMIT) c->frames[c->view.count++]=frame;
    }
}

static bool source_matches(const struct app_network *s, const struct network_csi *c)
{
    const app_network_link_snapshot_t *l=&s->snapshot.link;
    return s->snapshot.online && !s->snapshot.setup_open && !s->scan.running &&
        !atomic_load(&s->disconnected) && l->valid && l->generation==c->source.network_generation &&
        l->channel==c->source.channel && !memcmp(l->bssid,c->source.bssid,6);
}

static void start(struct app_network *s, struct network_csi *c, uint32_t now)
{
    const app_network_link_snapshot_t *l=&s->snapshot.link;
    const app_csi_source_t source={.network_generation=l->generation,.channel=l->channel,
        .bssid={l->bssid[0],l->bssid[1],l->bssid[2],l->bssid[3],l->bssid[4],l->bssid[5]}};
    app_network_csi_evidence_t e={0};
    esp_err_t error=ESP_ERR_INVALID_STATE;
    if (c->observe) (void)c->observe(&e);
    if (!s->snapshot.online || s->snapshot.setup_open || s->scan.running ||
        atomic_load(&s->disconnected) || !l->valid || (uint32_t)(now-l->read_ms)>1000U ||
        !c->observe || e.propulsion_prepared || e.head_driving ||
        next_nonce==UINT32_MAX || !disable(c)) goto failed;

    if (!c->probe) {
        const size_t bytes=app_csi_probe_storage_bytes();
        void *storage=heap_caps_malloc(bytes,MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);
        if (storage) c->probe=app_csi_probe_init(storage,bytes);
        if (!c->probe) { free(storage); error=ESP_ERR_NO_MEM; goto failed; }
    }
    if (!c->frames)
        c->frames=heap_caps_malloc(FRAME_LIMIT*sizeof(*c->frames),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if (!c->frames) {
        if (!c->view.exportable) { free(c->probe); c->probe=NULL; }
        error=ESP_ERR_NO_MEM; goto failed;
    }
    app_csi_snapshot_t initial;
    if (!app_csi_probe_read(c->probe,&initial)) goto failed;
    wifi_csi_config_t config, actual={0};
    app_csi_s31_config(&config);
    /* The MAC enable bit is also set by the configuration call. Roll it back
     * on any later failure; the callback gate is still closed. */
    c->csi_on=true;
    error=esp_wifi_set_csi_config(&config);
    if (error!=ESP_OK) goto failed;
    error=esp_wifi_get_csi_config(&actual);
    if (error!=ESP_OK) goto failed;
    error=ESP_ERR_INVALID_RESPONSE;
    if (!app_csi_s31_filter_matches(&actual)) {
        ESP_LOGW(TAG,"unexpected MAC filter: enable=%u legacy=%u force=%u ht20=%u ht40=%u vht=%u su=%u mu=%u dcm=%u bf=%u stbc=%u",
            (unsigned)actual.enable,(unsigned)actual.acquire_csi_legacy,(unsigned)actual.acquire_csi_force_lltf,
            (unsigned)actual.acquire_csi_ht20,(unsigned)actual.acquire_csi_ht40,(unsigned)actual.acquire_csi_vht,
            (unsigned)actual.acquire_csi_su,(unsigned)actual.acquire_csi_mu,(unsigned)actual.acquire_csi_dcm,
            (unsigned)actual.acquire_csi_beamformed,(unsigned)actual.acquire_csi_he_stbc_mode);
        goto failed;
    }
    const uint32_t nonce=++next_nonce;
    error=esp_wifi_set_csi_rx_cb(received,(void *)(uintptr_t)nonce);
    if (error!=ESP_OK) goto failed;
    c->registered=true;
    /* Leave admission closed until both the driver and the new run are ready. */
    error=esp_wifi_set_csi(true);
    if (error!=ESP_OK) goto failed;
    error=ESP_ERR_INVALID_STATE;
    if (!app_csi_probe_begin(c->probe,&source,&c->core_run)) goto failed;
    c->initial=initial; c->source=source;
    c->simulated=s->snapshot.simulated;
    c->started=network_now_ms(); c->start_us=(uint64_t)esp_timer_get_time();
    c->still=c->observed=false; c->motion_epoch=0;
    c->requested_label=0; c->want_stop=false;
    c->view=(app_network_csi_status_t){.run=c->core_run,.limit=FRAME_LIMIT,.available=true,
        .remaining_ms=c->duration,.state=APP_NETWORK_CSI_ACTIVE,.reason=""};
    callback_owner=c;
    atomic_store(&admitted,nonce);
    ESP_LOGI(TAG,"start run=%" PRIu32 " channel=%u internal=%u psram=%u",
        c->core_run,(unsigned)source.channel,(unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT),
        (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    return;

failed:
    (void)disable(c);
    if (!c->view.exportable && !c->registered && !c->csi_on && !atomic_load(&callbacks)) {
        free(c->probe); c->probe=NULL;
        free(c->frames); c->frames=NULL;
    }
    c->view.state=c->view.exportable ? APP_NETWORK_CSI_FROZEN : APP_NETWORK_CSI_FAILED;
    c->view.error=error;
    /* A failed attempt leaves the previous completed export intact. */
    if (!c->view.exportable) c->view.reason="start-failed";
    ESP_LOGW(TAG,"start rejected: %s",esp_err_to_name(error));
}

void network_csi_init(struct app_network *s)
{
    struct network_csi *c=calloc(1,sizeof(*c));
    if (!c) return;
    c->lock=xSemaphoreCreateMutex();
    if (!c->lock) { free(c); return; }
    c->view.available=true; c->view.limit=FRAME_LIMIT; c->view.reason="";
    s->csi=c;
}

void network_csi_interrupt(struct app_network *s, const char *reason)
{
    struct network_csi *c=s->csi;
    if (!c) return;
    xSemaphoreTake(c->lock,portMAX_DELAY);
    stop(c,reason);
    xSemaphoreGive(c->lock);
}

void network_csi_radio_started(struct app_network *s)
{
    const esp_err_t error=esp_wifi_set_csi(false);
    if (error==ESP_OK) return;
    ESP_LOGW(TAG,"radio idle: %s",esp_err_to_name(error));
    struct network_csi *c=s->csi;
    if (!c) return;
    xSemaphoreTake(c->lock,portMAX_DELAY);
    c->csi_on=true; /* Retry from the owner tick without stopping Wi-Fi. */
    c->view.error=error;
    xSemaphoreGive(c->lock);
}

void network_csi_dispose(struct app_network *s)
{
    struct network_csi *c=s->csi;
    if (!c) return;
    /* Called after Wi-Fi deinit (or before worker creation). Any callback that
     * already passed admission owns a reference until its bounded copy ends. */
    while (atomic_load(&callbacks)) vTaskDelay(1);
    callback_owner=NULL;
    vSemaphoreDelete(c->lock);
    free(c->frames); free(c->probe); free(c); s->csi=NULL;
}

void network_csi_tick(struct app_network *s)
{
    struct network_csi *c=s->csi;
    if (!c || xSemaphoreTake(c->lock,0)!=pdTRUE) return;
    const uint32_t now=network_now_ms();
    if (c->view.state==APP_NETWORK_CSI_PENDING) {
        if (c->want_stop) stop(c,"requested");
        else start(s,c,now);
    } else if (c->view.state==APP_NETWORK_CSI_ACTIVE) {
        app_network_csi_evidence_t e={0};
        const bool valid=c->observe && c->observe(&e);
        const uint32_t elapsed=now-c->started;
        if (c->want_stop) stop(c,"requested");
        else if (!source_matches(s,c)) stop(c,"source-changed");
        else if (e.propulsion_prepared || e.head_driving) stop(c,"control-prepared");
        else if (elapsed>=c->duration) stop(c,"time-limit");
        else {
            const bool still=valid && e.still;
            if (!c->observed || c->still!=still) {
                if (++c->motion_epoch==0) ++c->motion_epoch;
                c->observed=true; c->still=still; c->still_since=now;
            }
            const app_csi_motion_t motion={.at_us=valid ? e.at_us : 0,
                .epoch=valid ? c->motion_epoch : 0,.head_locked=valid && !e.head_driving,
                .stationary=still && (uint32_t)(now-c->still_since)>=STILL_MS,
                .commanded_motion=e.propulsion_prepared || e.head_driving};
            (void)app_csi_probe_motion(c->probe,&motion);
            if ((uint32_t)(now-c->label_ms)>=LABEL_MS) c->requested_label=0;
            if (c->requested_label!=c->view.label &&
                app_csi_probe_mark(c->probe,(app_csi_label_t)c->requested_label))
                c->view.label=c->requested_label;
            c->view.remaining_ms=c->duration-elapsed;
            drain(c);
            if (c->view.count==FRAME_LIMIT) stop(c,"buffer-full");
        }
    }
    if (c->view.state==APP_NETWORK_CSI_STOPPING) {
        if (disable(c) && app_csi_probe_stop(c->probe)) {
            drain(c);
            if (app_csi_probe_read(c->probe,&c->final)) {
                c->view.state=APP_NETWORK_CSI_FROZEN;
                c->view.exportable=true;
                ESP_LOGI(TAG,"stop run=%" PRIu32 " reason=%s frames=%" PRIu32,
                    c->core_run,c->view.reason,c->view.count);
            }
        }
    } else if (c->view.state!=APP_NETWORK_CSI_ACTIVE && (c->registered || c->csi_on)) {
        (void)disable(c);
    }
    xSemaphoreGive(c->lock);
}

void app_network_csi_bind(app_network_handle_t s, app_network_csi_observe_t observe)
{
    if (!s || !s->csi) return;
    struct network_csi *c=s->csi;
    xSemaphoreTake(c->lock,portMAX_DELAY);
    c->observe=observe;
    xSemaphoreGive(c->lock);
}

bool app_network_csi_request(app_network_handle_t s, app_network_csi_action_t action,
    uint32_t run, unsigned value, app_network_csi_status_t *out)
{
    if (!out) return false;
    *out=(app_network_csi_status_t){.reason=""};
    if (!s || !s->csi) return action==APP_NETWORK_CSI_READ;
    struct network_csi *c=s->csi;
    if (xSemaphoreTake(c->lock,0)!=pdTRUE) return false;
    const app_network_csi_state_t state=c->view.state;
    bool ok=true;
    if (action==APP_NETWORK_CSI_START && run==c->view.run && !c->registered && !c->csi_on &&
        (state==APP_NETWORK_CSI_IDLE || state==APP_NETWORK_CSI_FROZEN || state==APP_NETWORK_CSI_FAILED) &&
        (value==15U || value==25U)) {
        c->duration=value*1000U; c->want_stop=false; c->view.error=0;
        c->view.state=APP_NETWORK_CSI_PENDING;
    } else if (action==APP_NETWORK_CSI_MARK && run==c->view.run &&
        state==APP_NETWORK_CSI_ACTIVE && value<=APP_CSI_SELF_MOVING && !c->want_stop) {
        c->requested_label=value; c->label_ms=network_now_ms();
    } else if (action==APP_NETWORK_CSI_STOP && run==c->view.run &&
        (state==APP_NETWORK_CSI_ACTIVE || state==APP_NETWORK_CSI_PENDING)) {
        c->want_stop=true;
    } else if (action!=APP_NETWORK_CSI_READ) ok=false;
    *out=c->view;
    xSemaphoreGive(c->lock);
    return ok;
}

void app_network_csi_unlabel(app_network_handle_t s)
{
    if (!s || !s->csi) return;
    struct network_csi *c=s->csi;
    if (xSemaphoreTake(c->lock,0)!=pdTRUE) return; /* Independent label lease expires. */
    c->requested_label=0;
    xSemaphoreGive(c->lock);
}

size_t app_network_csi_chunk(app_network_handle_t s, uint32_t run, uint32_t cursor,
    const char boot[33], char *out, size_t capacity)
{
    if (!s || !s->csi || !out || !capacity) return 0;
    struct network_csi *c=s->csi;
    app_csi_frame_t frames[2];
    app_csi_snapshot_t initial, final;
    if (xSemaphoreTake(c->lock,pdMS_TO_TICKS(200U))!=pdTRUE) return 0;
    const uint32_t count=c->view.count;
    if (c->view.state!=APP_NETWORK_CSI_FROZEN || !c->view.exportable ||
        run!=c->view.run || cursor>count+1U || !run) {
        xSemaphoreGive(c->lock); return 0;
    }
    const app_csi_source_t source=c->source;
    const uint64_t start_us=c->start_us;
    const bool simulated=c->simulated;
    const char *reason=c->view.reason;
    initial=c->initial; final=c->final;
    const unsigned lines=cursor<count+1U ? 2U : 1U;
    for (unsigned i=0;i<lines;i++)
        if (cursor+i>0 && cursor+i<=count) frames[i]=c->frames[cursor+i-1U];
    xSemaphoreGive(c->lock);

    size_t used=0;
    for (unsigned i=0;i<lines;i++) {
        int n;
        char *line=out+used;
        const size_t room=capacity-used;
        if (cursor+i==0) {
            const esp_app_desc_t *app=esp_app_get_description();
            const unsigned char *mac=source.bssid;
            n=snprintf(line,room,"{\"schema\":\"airboat.csi.session.v1\",\"capture_id\":\"%s-%" PRIu32
                "\",\"simulated\":%s,\"target\":\"esp32s31\",\"requested_iq_bits\":8,"
                "\"layout_verified\":false,\"mac_filter_verified\":true,\"transport\":\"passive-sta\",\"boot_id\":\"%s\","
                "\"firmware\":\"%.32s\",\"idf\":\"%.32s\",\"start_us\":%" PRIu64
                ",\"run\":%" PRIu32 ",\"network_generation\":%" PRIu32
                ",\"channel\":%u,\"source\":\"%02x%02x%02x%02x%02x%02x\"}\n",
                boot,run,simulated ? "true" : "false",boot,app->version,app->idf_ver,start_us,run,source.network_generation,
                source.channel,mac[0],mac[1],mac[2],mac[3],mac[4],mac[5]);
        } else if (cursor+i==count+1U) {
            const uint32_t accepted=final.accepted-initial.accepted;
            n=snprintf(line,room,"{\"schema\":\"airboat.csi.end.v1\",\"reason\":\"%s\","
                "\"exported_frames\":%" PRIu32 ",\"accepted\":%" PRIu32 ",\"queued\":%" PRIu32
                ",\"discarded\":%" PRIu32 ",\"full_drops\":%" PRIu32 ",\"contended_drops\":%" PRIu32
                ",\"source_drops\":%" PRIu32 ",\"invalid_drops\":%" PRIu32 ",\"old_run_drops\":%" PRIu32 "}\n",
                reason,count,accepted,final.queued,accepted-count-final.queued,final.full_drops-initial.full_drops,
                final.contended_drops-initial.contended_drops,final.source_drops-initial.source_drops,
                final.invalid_drops-initial.invalid_drops,final.old_run_drops-initial.old_run_drops);
        } else {
            const size_t bytes=app_csi_frame_json(&frames[i],simulated,line,room);
            if (!bytes || bytes+1U>=room) return 0;
            line[bytes]='\n'; line[bytes+1U]='\0'; n=(int)bytes+1;
        }
        if (n<=0 || (size_t)n>=room) return 0;
        used+=(size_t)n;
    }
    return used;
}
#endif
