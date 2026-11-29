// SPDX-License-Identifier: Apache-2.0
#include "remote_internal.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

static void worker(void *context)
{
    struct app_remote *s = context;
    for (;;) {
        /* Wi-Fi and HTTP lifecycle calls never run with the service mutex held. */
        app_network_snapshot_t network = {0};
        const bool online = app_network_read(s->network, &network) == APP_NETWORK_OK &&
            network.online && !network.setup_open;
        remote_os_lock(s->os);
        if (s->desired && (network.setup_open || (online && strcmp(s->session_ip, network.ip)) ||
            (!online && !s->view.paired))) {
            remote_core_close(s);
            s->desired = false;
        } else if (s->desired && !online) {
            remote_core_suspend(s);
        }
        s->net = network;
        const uint32_t now = remote_os_now();
        app_radio_probe_ingest(s->radio, &network.link, now, s->view.paired && online &&
            (uint32_t)(now - s->last_contact) < REMOTE_CONTROL_IDLE_MS);
        s->connected = online;
        remote_core_tick(s, remote_os_now());
        const bool stop = s->stopping;
        const bool wanted = s->desired && online && !stop;
        remote_os_unlock(s->os);
        if (wanted && !s->http) {
            const bool started = remote_http_start(s);
            remote_os_lock(s->os);
            s->view.serving = started;
            if (!started) { s->view.error = APP_REMOTE_IO; remote_core_close(s); s->desired = false; }
            remote_os_unlock(s->os);
        } else if ((!wanted || stop) && s->http) {
            const bool stopped = remote_http_stop(s);
            remote_os_lock(s->os);
            s->view.serving = !stopped;
            if (!stopped) s->view.error = APP_REMOTE_IO;
            remote_os_unlock(s->os);
        }
        if (stop && !s->http) break;
        remote_os_pause();
    }
}

app_remote_result_t app_remote_create(app_motor_control_handle_t control,
    app_network_handle_t network, app_remote_handle_t *out)
{
    if (!control || !network || !out) return APP_REMOTE_ARGUMENT;
    *out = NULL;
    struct app_remote *s = calloc(1, sizeof(*s));
    if (!s) return APP_REMOTE_MEMORY;
    s->control = control; s->network = network; s->view.simulated = remote_os_simulated();
    s->os = remote_os_create();
    void *probe_storage = remote_os_probe_storage(app_radio_probe_storage_bytes());
    s->radio = app_radio_probe_init(probe_storage, app_radio_probe_storage_bytes());
    unsigned char bytes[16];
    if (!s->os || !remote_os_random(bytes, sizeof(bytes))) {
        if (s->os) remote_os_destroy(s->os);
        free(probe_storage); free(s); return APP_REMOTE_MEMORY;
    }
    for (unsigned i = 0; i < sizeof(bytes); ++i) snprintf(s->boot+i*2, 3, "%02x", bytes[i]);
    if (!remote_os_start(s->os, worker, s)) {
        remote_os_destroy(s->os); free(probe_storage); free(s); return APP_REMOTE_MEMORY;
    }
    *out = s; return APP_REMOTE_OK;
}

app_remote_result_t app_remote_set_open(app_remote_handle_t s, bool open)
{
    if (!s) return APP_REMOTE_ARGUMENT;
    remote_os_lock(s->os);
    app_remote_result_t result = APP_REMOTE_OK;
    if (s->stopping) result = APP_REMOTE_IO;
    else if (!open) { remote_core_close(s); s->desired = false; }
    else if (!s->desired) {
        if (!s->connected) { s->view.error = APP_REMOTE_IO; result = APP_REMOTE_IO; }
        else if (!remote_core_new_session(s)) result = APP_REMOTE_IO;
        else {
            s->desired = true; s->view.open = true; s->view.error = 0;
            memcpy(s->session_ip, s->net.ip, sizeof(s->session_ip));
            snprintf(s->view.url, sizeof(s->view.url), "http://%s:%u",
                s->view.simulated ? "127.0.0.1" : s->net.ip, APP_REMOTE_PORT);
        }
    }
    remote_os_unlock(s->os);
    return result;
}

app_remote_result_t app_remote_read(app_remote_handle_t s, app_remote_snapshot_t *out)
{
    if (!s || !out) return APP_REMOTE_ARGUMENT;
    remote_os_lock(s->os); *out = s->view; remote_os_unlock(s->os);
    return APP_REMOTE_OK;
}

bool app_remote_take_experience(app_remote_handle_t s,app_experience_request_t *out)
{
    if (!s || !out) return false;
    remote_os_lock(s->os);
    const bool pending=s->experience_pending;
    if (pending) { *out=s->experience_request; s->experience_pending=false; }
    remote_os_unlock(s->os);
    return pending;
}
void app_remote_publish_experience(app_remote_handle_t s,const app_experience_snapshot_t *snapshot)
{
    if (!s || !snapshot) return;
    remote_os_lock(s->os); s->experience=*snapshot; remote_os_unlock(s->os);
}

int remote_dispatch(struct app_remote *s, const char *body, size_t bytes,
    char *response, size_t capacity)
{
    remote_os_lock(s->os);
    remote_core_tick(s, remote_os_now());
    const int code = remote_core_request(s, body, bytes, response, capacity, remote_os_now());
    remote_os_unlock(s->os);
    return code;
}

int remote_dispatch_stream(struct app_remote *s, const char *body, size_t bytes,
    char *response, size_t capacity)
{
    remote_os_lock(s->os);
    remote_core_tick(s, remote_os_now());
    const int code=remote_core_stream_request(s,body,bytes,response,capacity,remote_os_now());
    remote_os_unlock(s->os);
    return code;
}

bool app_remote_take_performance(app_remote_handle_t s, app_remote_performance_request_t *out)
{
    if (!s || !out) return false;
    remote_os_lock(s->os);
    const bool pending=s->performance_pending;
    if (pending) { *out=s->performance_request; s->performance_pending=false; }
    remote_os_unlock(s->os);
    return pending;
}
void app_remote_publish_performance(app_remote_handle_t s, const app_remote_performance_snapshot_t *snapshot)
{
    if (!s || !snapshot) return;
    remote_os_lock(s->os); s->performance=*snapshot; remote_os_unlock(s->os);
}

void app_remote_publish_workbench(app_remote_handle_t s, const app_remote_workbench_t *snapshot)
{
    if (!s || !snapshot) return;
    remote_os_lock(s->os);
    s->workbench = *snapshot;
    remote_os_unlock(s->os);
}

bool app_remote_offer_photo(void *handle, uint8_t *data, size_t size)
{
    struct app_remote *s = handle;
    if (!s || (data && (size < 4U || size > REMOTE_PHOTO_LIMIT)) || (!data && size))
        return false;
    uint32_t crc = UINT32_MAX;
    for (size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (unsigned b = 0; b < 8; ++b)
            crc = (crc >> 1U) ^ ((crc & 1U) ? 0xedb88320U : 0U);
    }
    remote_os_lock(s->os);
    const bool available = !s->stopping && !s->photo && !s->ready && !s->waiting &&
        !s->release_pending && !s->safety.armed && !s->safety.emergency_stop_latched &&
        !s->motor.enabled && !s->motor.fault;
    if (available && data) {
        if (++s->photo_id == 0U) ++s->photo_id;
        s->photo = data; s->photo_size = size; s->photo_crc = ~crc;
        s->photo_activity = s->journal.active ? s->journal.activity : 0U;
        if (s->photo_activity) ++s->journal.photos;
    }
    remote_os_unlock(s->os);
    return available;
}

bool app_remote_apply_activity(void *handle, app_activity_action_t action,
    uint32_t voice_generation, const char *note, char *reply, size_t capacity)
{
    struct app_remote *s = handle;
    if (!s || !reply || !capacity) return false;
    remote_os_lock(s->os);
    bool ok = false;
    if (s->stopping) snprintf(reply, capacity, "手账暂时不可用。");
    else ok = remote_journal_apply(&s->journal, action, remote_os_now(),
        voice_generation, note, reply, capacity);
    remote_os_unlock(s->os);
    return ok;
}

int remote_dispatch_photo(struct app_remote *s, const char *body, size_t bytes,
    uint8_t *chunk, size_t *length)
{
    remote_os_lock(s->os);
    const uint32_t now = remote_os_now();
    remote_core_tick(s, now);
    const int code = remote_core_photo_read(s, body, bytes, chunk, length, now);
    remote_os_unlock(s->os);
    return code;
}

app_remote_result_t app_remote_destroy(app_remote_handle_t *handle)
{
    if (!handle) return APP_REMOTE_ARGUMENT;
    struct app_remote *s = *handle;
    if (!s) return APP_REMOTE_OK;
    remote_os_lock(s->os);
    remote_core_close(s); s->desired = false; s->stopping = true;
    remote_os_unlock(s->os);
    if (!remote_os_join(s->os)) return APP_REMOTE_TIMEOUT;
    free(s->photo);
    free(s->radio);
    remote_os_destroy(s->os); free(s); *handle = NULL;
    return APP_REMOTE_OK;
}
