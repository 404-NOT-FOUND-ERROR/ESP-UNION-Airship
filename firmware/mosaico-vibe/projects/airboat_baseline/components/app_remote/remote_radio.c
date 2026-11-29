// SPDX-License-Identifier: Apache-2.0
#include "remote_internal.h"
#include <stdio.h>
#include <string.h>

#define RADIO_EXPORT_BATCH 4U

static int failure(char *out, size_t capacity, int code, const char *error)
{
    snprintf(out, capacity, "{\"error\":\"%s\"}", error); return code;
}
static bool same_command(const remote_radio_request_t *a, const remote_radio_request_t *b)
{
    return a->operation == b->operation && a->command == b->command && a->run == b->run &&
        a->arg0 == b->arg0 && a->arg1 == b->arg1;
}
static int status(struct app_remote *s, char *out, size_t capacity, uint32_t now)
{
    app_radio_probe_snapshot_t p;
    app_radio_probe_read(s->radio, &p);
    const app_network_link_snapshot_t *link = &s->net.link;
    const bool valid = link->valid && link->generation == s->net.generation &&
        (uint32_t)(now - link->read_ms) <= APP_NETWORK_LINK_MAX_AGE_MS;
    const int n = snprintf(out, capacity,
        "{\"error\":\"\",\"radio\":{\"available\":%s,\"recording\":%s,\"run\":%lu,\"command\":%lu,"
        "\"role\":%u,\"label\":%u,\"distance_mm\":%lu,\"oldest\":%lu,\"latest\":%lu,\"count\":%lu,"
        "\"overwritten\":%lu,\"trend\":\"%s\",\"valid\":%s,\"read_ms\":%lu,\"read_age_ms\":%lu,"
        "\"measurement_age_known\":false,\"sample_seq\":%lu,\"network_generation\":%lu,"
        "\"rssi_dbm\":%d,\"channel\":%u,\"bssid\":\"%02x%02x%02x%02x%02x%02x\","
        "\"ftm_responder\":%s,\"read_error\":%ld,\"simulated\":%s,\"capacity\":%u,\"missed_reads\":%lu,"
        "\"parameters\":{\"interval_ms\":%u,\"window\":%u,\"median_points\":3,\"delta_db\":%d,\"stable_db\":%d,\"confirm_reads\":%u}}}",
        s->radio ? "true" : "false", p.recording ? "true" : "false",
        (unsigned long)p.run, (unsigned long)s->radio_last_command.command, (unsigned)p.role,
        (unsigned)p.label, (unsigned long)p.distance_mm, (unsigned long)p.oldest,
        (unsigned long)p.latest, (unsigned long)p.count, (unsigned long)p.overwritten,
        app_radio_probe_trend_name(valid && p.recording ? p.trend : APP_RADIO_UNKNOWN), valid ? "true" : "false",
        (unsigned long)link->read_ms, (unsigned long)(now - link->read_ms),
        (unsigned long)link->sequence, (unsigned long)link->generation, link->rssi_dbm,
        link->channel, link->bssid[0], link->bssid[1], link->bssid[2], link->bssid[3],
        link->bssid[4], link->bssid[5], link->ftm_responder ? "true" : "false", (long)link->error,
        s->view.simulated ? "true" : "false", APP_RADIO_PROBE_CAPACITY, (unsigned long)p.missed_reads,
        APP_NETWORK_LINK_INTERVAL_MS, APP_RADIO_TREND_WINDOW, APP_RADIO_TREND_DELTA_DB,
        APP_RADIO_TREND_STABLE_DB, APP_RADIO_TREND_CONFIRM);
    return n < 0 || (size_t)n >= capacity ? failure(out, capacity, 409, "radio-buffer") : 200;
}
static int records(struct app_remote *s, const remote_radio_request_t *r, char *out, size_t capacity)
{
    app_radio_probe_snapshot_t p;
    app_radio_probe_read(s->radio, &p);
    if (r->run != p.run || r->arg0 > p.latest)
        return failure(out, capacity, 409, "radio-run");
    uint32_t next = r->arg0;
    const bool gap = p.count && next < p.oldest - 1U;
    if (gap) next = p.oldest - 1U;
    int n = snprintf(out, capacity,
        "{\"error\":\"\",\"run\":%lu,\"oldest\":%lu,\"latest\":%lu,\"overwritten\":%lu,\"gap\":%s,\"records\":[",
        (unsigned long)p.run, (unsigned long)p.oldest, (unsigned long)p.latest,
        (unsigned long)p.overwritten, gap ? "true" : "false");
    if (n < 0 || (size_t)n >= capacity) return failure(out, capacity, 409, "radio-buffer");
    size_t used = (size_t)n;
    for (unsigned count = 0; count < RADIO_EXPORT_BATCH && next < p.latest; ++count) {
        app_radio_record_t row;
        if (!app_radio_probe_record(s->radio, p.run, ++next, &row))
            return failure(out, capacity, 409, "radio-run");
        const app_network_link_snapshot_t *a = &row.link;
        n = snprintf(out + used, capacity - used,
            "%s[%lu,%lu,%lu,%lu,%u,%d,%u,\"%02x%02x%02x%02x%02x%02x\",%u,%ld,%u,%lu,%u,%u]",
            count ? "," : "", (unsigned long)row.id, (unsigned long)a->sequence,
            (unsigned long)a->read_ms, (unsigned long)a->generation, a->valid ? 1U : 0U,
            a->rssi_dbm, a->channel, a->bssid[0], a->bssid[1], a->bssid[2], a->bssid[3],
            a->bssid[4], a->bssid[5], a->ftm_responder ? 1U : 0U, (long)a->error,
            row.label, (unsigned long)row.distance_mm, row.trend, row.paired ? 1U : 0U);
        if (n < 0 || (size_t)n >= capacity - used) return failure(out, capacity, 409, "radio-buffer");
        used += (size_t)n;
    }
    n = snprintf(out + used, capacity - used, "],\"next\":%lu}", (unsigned long)next);
    return n < 0 || (size_t)n >= capacity - used ? failure(out, capacity, 409, "radio-buffer") : 200;
}
void remote_radio_unlabel(struct app_remote *s)
{
    (void)app_radio_probe_mark(s->radio, APP_RADIO_LABEL_UNKNOWN, 0);
}
int remote_radio_request(struct app_remote *s, const remote_radio_request_t *r,
    char *out, size_t capacity, uint32_t now)
{
    if (r->operation == REMOTE_RADIO_STATUS) {
        s->last_contact = now; return status(s, out, capacity, now);
    }
    if (!s->radio) return failure(out, capacity, 409, "radio-memory");
    if (r->operation == REMOTE_RADIO_GET) {
        const int code = records(s, r, out, capacity);
        if (code == 200) s->last_contact = now;
        return code;
    }
    /* This sequence is independent of motor sequence, epoch, ticket and lease. */
    if (!r->command || r->command < s->radio_last_command.command ||
        (r->command == s->radio_last_command.command && !same_command(r, &s->radio_last_command)))
        return failure(out, capacity, 409, "radio-sequence");
    if (r->command == s->radio_last_command.command) {
        s->last_contact = now; return status(s, out, capacity, now);
    }
    app_radio_probe_snapshot_t p;
    app_radio_probe_read(s->radio, &p);
    if (r->run != p.run) return failure(out, capacity, 409, "radio-run");
    if (r->operation == REMOTE_RADIO_START) {
        if (s->ready || s->waiting || s->release_pending || s->motor.enabled || s->safety.armed)
            return failure(out, capacity, 409, "radio-busy");
        if (!app_radio_probe_start(s->radio, (app_radio_role_t)r->arg0))
            return failure(out, capacity, 400, "radio-argument");
    } else if (r->operation == REMOTE_RADIO_MARK) {
        if (!app_radio_probe_mark(s->radio, (app_radio_label_t)r->arg0, r->arg1))
            return failure(out, capacity, 400, "radio-argument");
    } else if (r->operation == REMOTE_RADIO_STOP) app_radio_probe_stop(s->radio);
    else return failure(out, capacity, 400, "radio-argument");
    s->radio_last_command = *r;
    s->last_contact = now;
    return status(s, out, capacity, now);
}
