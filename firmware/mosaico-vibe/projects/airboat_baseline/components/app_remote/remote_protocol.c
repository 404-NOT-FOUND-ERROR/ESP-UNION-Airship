// SPDX-License-Identifier: Apache-2.0
#include "remote_internal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PAIR_WINDOW_MS 120000U
#define PAIR_BACKOFF_MS 30000U
#define MOTOR_ACK_MS 1000U
typedef struct { const char *p, *end; } cursor_t;
typedef struct { const char *p; size_t size; } word_t;

static word_t word(cursor_t *c)
{
    while (c->p < c->end && *c->p == ' ') ++c->p;
    word_t w = {c->p, 0};
    while (c->p < c->end && *c->p != ' ') {
        if ((unsigned char)*c->p < 33 || (unsigned char)*c->p > 126) return (word_t){0};
        ++c->p; ++w.size;
    }
    return w;
}
static bool equal(word_t w, const char *value)
{
    const size_t n = strlen(value);
    if (w.size != n) return false;
    unsigned different = 0;
    for (size_t i = 0; i < n; ++i) different |= (unsigned char)w.p[i] ^ (unsigned char)value[i];
    return !different;
}
static bool hex_id(word_t w)
{
    if (w.size != 32) return false;
    for (unsigned i = 0; i < 32; ++i)
        if (!((w.p[i] >= '0' && w.p[i] <= '9') || (w.p[i] >= 'a' && w.p[i] <= 'f'))) return false;
    return true;
}
static bool number(cursor_t *c, uint32_t *out)
{
    word_t w = word(c);
    if (!w.size || w.size > 10) return false;
    uint64_t n = 0;
    for (size_t i = 0; i < w.size; ++i) {
        if (w.p[i] < '0' || w.p[i] > '9') return false;
        n = n*10 + (unsigned)(w.p[i]-'0');
        if (n > UINT32_MAX) return false;
    }
    *out = (uint32_t)n;
    return true;
}
static bool axis_value(cursor_t *c, int16_t *out)
{
    word_t w = word(c);
    const bool negative = w.size && w.p[0] == '-';
    if (!w.size || w.size > (negative ? 5U : 4U) || (negative && w.size == 1)) return false;
    int value = 0;
    for (size_t i = negative ? 1U : 0U; i < w.size; ++i) {
        if (w.p[i] < '0' || w.p[i] > '9') return false;
        value = value*10 + w.p[i]-'0';
        if (value > APP_MOTOR_CONTROL_MANUAL_MAX) return false;
    }
    *out = (int16_t)(negative ? -value : value);
    return true;
}
static bool done(cursor_t c)
{
    while (c.p < c.end && *c.p == ' ') ++c.p;
    return c.p == c.end;
}
static bool session_matches(struct app_remote *s, cursor_t *c)
{
    return s->view.paired && equal(word(c), s->boot) && equal(word(c), s->token) &&
        equal(word(c), s->client);
}
static bool random_id(char out[REMOTE_ID_BYTES])
{
    unsigned char bytes[16];
    if (!remote_os_random(bytes, sizeof(bytes))) return false;
    for (unsigned i = 0; i < sizeof(bytes); ++i) snprintf(out+i*2, 3, "%02x", bytes[i]);
    return true;
}
static void cancel_performance(struct app_remote *s)
{
    if (!s->performance_pending && !s->performance.owned && !s->performance.active) return;
    if (s->performance_pending && s->performance_request.action==APP_REMOTE_PERFORM_STOP) return;
    if (++s->performance_sequence==0U) ++s->performance_sequence;
    s->performance_request=(app_remote_performance_request_t){.action=APP_REMOTE_PERFORM_CANCEL,
        .sequence=s->performance_sequence,.issued_ms=remote_os_now()};
    s->performance_pending=true;
}
static void stop_motion(struct app_remote *s)
{
    if (s->ready || s->waiting || s->release_pending ||
        (s->motor.enabled && s->motor.source == APP_MOTOR_CONTROL_SOURCE_PHONE))
        (void)app_motor_control_post(s->control, APP_MOTOR_CONTROL_ACTION_DISARM);
    s->ready = s->waiting = s->release_pending = false;
    s->has_ticket = false;
    memset(s->tickets, 0, sizeof(s->tickets));
}

bool remote_core_new_session(struct app_remote *s)
{
    uint32_t random;
    if (!random_id(s->token) || !remote_os_random(&random, sizeof(random))) return false;
    stop_motion(s);
    /* A local open stops any queued local action before advertising control. */
    if (app_motor_control_post(s->control, APP_MOTOR_CONTROL_ACTION_DISARM) != APP_MOTOR_CONTROL_OK)
        return false;
    snprintf(s->code, sizeof(s->code), "%06lu", (unsigned long)(random % 1000000U));
    memcpy(s->view.code, s->code, sizeof(s->code));
    s->client[0] = '\0'; s->view.paired = false; s->sequence = 0;
    s->experience_pending=false;
    s->last_contact = remote_os_now();
    s->view.timed_out = false;
    return true;
}

void remote_core_close(struct app_remote *s)
{
    cancel_performance(s);
    remote_radio_unlabel(s);
#if CONFIG_ESP_WIFI_CSI_ENABLED
    app_network_csi_unlabel(s->network);
#endif
    stop_motion(s);
    s->view.open = s->view.paired = s->view.ready = s->view.pending = false;
    memset(s->token, 0, sizeof(s->token));
    memset(s->code, 0, sizeof(s->code));
    memset(s->view.code, 0, sizeof(s->view.code));
    memset(s->client, 0, sizeof(s->client));
    /* Pending triggers belong to the paired connection; an admitted local timer
     * continues independently of the browser heartbeat. */
    s->experience_pending=false;
}

void remote_core_suspend(struct app_remote *s)
{
    cancel_performance(s);
    /* Browser sleep loses control, not the boot-lifetime pairing capability. */
    remote_radio_unlabel(s);
#if CONFIG_ESP_WIFI_CSI_ENABLED
    app_network_csi_unlabel(s->network);
#endif
    stop_motion(s);
    s->experience_pending = false;
}

void remote_core_tick(struct app_remote *s, uint32_t now)
{
    if (app_motor_control_read_manual(s->control, &s->motor) != APP_MOTOR_CONTROL_OK ||
        app_motor_control_read(s->control, &s->safety) != APP_MOTOR_CONTROL_OK) {
        stop_motion(s); s->view.error = APP_REMOTE_IO;
    }
    if (s->desired && !s->view.paired && (uint32_t)(now-s->last_contact) >= PAIR_WINDOW_MS) {
        remote_core_close(s); s->desired = false; s->view.timed_out = true;
    } else if (s->desired && s->view.paired &&
        (uint32_t)(now-s->last_contact) >= REMOTE_CONTROL_IDLE_MS) {
        remote_core_suspend(s);
    }
    const bool owned = s->motor.enabled && s->motor.source == APP_MOTOR_CONTROL_SOURCE_PHONE;
    if (s->waiting && owned && s->motor.epoch != s->previous_epoch) {
        s->waiting = false; s->ready = true;
    } else if (s->release_pending && owned && s->motor.epoch != s->previous_epoch) {
        s->release_pending = false; s->ready = true;
    }
    if ((s->ready && !owned) ||
        ((s->ready || s->waiting || s->release_pending) &&
         (s->motor.fault || s->safety.emergency_stop_latched)) ||
        ((s->waiting || s->release_pending) && (uint32_t)(now-s->waiting_since) >= MOTOR_ACK_MS))
        stop_motion(s);
    s->view.ready = s->ready;
    s->view.pending = s->waiting || s->release_pending;
    s->view.estop = s->safety.emergency_stop_latched;
    s->view.fault = s->motor.fault;
    s->view.epoch = s->motor.epoch;
    s->view.sequence = s->sequence;
    for (unsigned i = 0; i < 3; ++i)
        s->view.applied[i] = (int16_t)((int)s->motor.applied_motor[i].input_a_permille -
            (int)s->motor.applied_motor[i].input_b_permille);
}

void remote_core_status(struct app_remote *s, char *response, size_t capacity,
    const char *error, bool include_token)
{
    const char *phase = !s->desired ? "closed" : s->motor.fault ? "fault" :
        s->safety.emergency_stop_latched ? "estop" : !s->view.paired ? "pairing" :
        s->waiting || s->release_pending ? "pending" : s->ready ? "ready" : "idle";
    snprintf(response, capacity,
        "{\"error\":\"%s\",\"phase\":\"%s\",\"boot\":\"%s\",\"token\":\"%s\","
        "\"epoch\":%lu,\"seq\":%lu,\"ticket\":%lu,\"ready\":%s,\"motors\":[%d,%d,%d],\"simulated\":%s,"
#if CONFIG_ESP_WIFI_CSI_ENABLED
        "\"desk_csi\":true,"
#endif
        "\"experience\":{\"phase\":%u,\"epoch\":%lu,\"remaining_ms\":%lu,\"turn\":%lu},"
        "\"performance\":{\"seq\":%lu,\"result\":%u,\"available\":%s,\"prepared\":%s,\"active\":%s,"
        "\"head_available\":%s,\"head_busy\":%s,\"head_offset\":%s,\"pose_valid\":%s,\"yaw\":%.1f,\"height_valid\":%s,\"height_cm\":%.1f,\"follow_phase\":%u,\"follow_camera\":%u,\"follow_head\":%u,\"follow_issue\":%u},"
        "\"photo\":{\"id\":%lu,\"bytes\":%lu,\"crc\":%lu,\"activity\":%lu},"
        "\"journal\":{\"pending\":%lu,\"active\":%lu,\"elapsed_ms\":%lu},\"workbench\":true}",
        error, phase, s->boot, include_token ? s->token : "",
        (unsigned long)s->motor.epoch, (unsigned long)s->sequence, (unsigned long)s->ticket,
        s->ready ? "true" : "false", s->view.applied[0], s->view.applied[1], s->view.applied[2],
        s->view.simulated ? "true" : "false",(unsigned)s->experience.phase,
        (unsigned long)s->experience.epoch,(unsigned long)s->experience.remaining_ms,
        (unsigned long)s->experience.voice_generation,
        (unsigned long)s->performance.sequence,(unsigned)s->performance.result,
        s->performance.available ? "true" : "false",s->performance.prepared ? "true" : "false",
        s->performance.active ? "true" : "false",
        s->performance.head_available ? "true" : "false",s->performance.head_busy ? "true" : "false",
        s->performance.head_offset ? "true" : "false",s->performance.attitude_valid ? "true" : "false",
        (double)s->performance.yaw_deg,s->performance.altitude_valid ? "true" : "false",
        (double)s->performance.altitude_cm,
        (unsigned)s->performance.follow_phase,(unsigned)s->performance.follow_camera,(unsigned)s->performance.follow_head,
        (unsigned)s->performance.follow_issue,
        (unsigned long)(!error[0] && s->photo ? s->photo_id : 0),
        (unsigned long)(!error[0] && s->photo ? s->photo_size : 0),
        (unsigned long)(!error[0] && s->photo ? s->photo_crc : 0),
        (unsigned long)(!error[0] && s->photo ? s->photo_activity : 0),
        (unsigned long)(!error[0] ? remote_journal_pending(&s->journal) : 0),
        (unsigned long)(!error[0] && s->journal.active ? s->journal.activity : 0),
        (unsigned long)(!error[0] && s->journal.active ? remote_os_now() - s->journal.started : 0));
}

static int reply(struct app_remote *s, char *out, size_t size, int code, const char *error,
    uint32_t now, bool include_token)
{
    if (code == 200) {
        if (++s->ticket == 0) ++s->ticket;
        s->issued_at = now; s->has_ticket = true;
        s->tickets[s->ticket_cursor].value=s->ticket;
        s->tickets[s->ticket_cursor].issued_ms=now;
        s->ticket_cursor=(uint8_t)((s->ticket_cursor+1U)%REMOTE_TICKET_HISTORY);
    } else ++s->view.rejected;
    remote_core_tick(s, now);
    remote_core_status(s, out, size, error, include_token);
    return code;
}

static size_t workbench_text(char *out, size_t limit, const char *text, size_t bytes)
{
    size_t used = 0;
    for (size_t at = 0; at < bytes && text[at];) {
        const unsigned char ch = (unsigned char)text[at];
        const size_t codepoint = ch < 0x80U ? 1U : ch < 0xe0U ? 2U : ch < 0xf0U ? 3U : 4U;
        const bool escape = ch == '"' || ch == '\\';
        const size_t encoded = ch < 0x20U || escape ? 2U : codepoint;
        if (used + encoded > limit || at + codepoint > bytes) break;
        if (ch < 0x20U) {
            out[used++] = '\\';
            out[used++] = ch == '\n' ? 'n' : ch == '\r' ? 'r' : 't';
        } else {
            if (escape) out[used++] = '\\';
            memcpy(out + used, text + at, codepoint);
            used += codepoint;
        }
        at += codepoint;
    }
    return used;
}

static int workbench_snapshot(const struct app_remote *s, char *out, size_t size)
{
    const app_remote_workbench_t *w = &s->workbench;
    const int head = snprintf(out, size,
        "{\"face\":{\"catalog\":\"%s\",\"semantic\":\"%s\",\"generation\":%lu,"
        "\"frame\":%u,\"frames\":%u,\"fps\":%u,\"active\":%s,\"playing\":%s,"
        "\"listening\":%s,\"listen_frame\":%u,\"mirror\":%s,\"loop\":%s},"
        "\"dialogue\":{\"phase\":\"%s\",\"turn\":%lu,\"revision\":%lu,\"input\":\"",
        w->catalog ? w->catalog : "", w->semantic ? w->semantic : "",
        (unsigned long)w->generation, (unsigned)w->frame, (unsigned)w->frames, (unsigned)w->fps,
        w->active ? "true" : "false", w->playing ? "true" : "false",
        w->listening ? "true" : "false", (unsigned)w->listen_frame, w->mirror ? "true" : "false",
        w->loop ? "true" : "false",
        w->phase, (unsigned long)w->turn, (unsigned long)w->revision);
    const char separator[] = "\",\"output\":\"";
    const char end[] = "\"}}";
    if (head < 0 || (size_t)head + sizeof(separator) + sizeof(end) >= size) {
        snprintf(out, size, "{\"error\":\"workbench-size\"}");
        return 500;
    }
    size_t used = (size_t)head;
    const size_t limit = size - used - (sizeof(separator) - 1U) - sizeof(end);
    const size_t input_limit = limit / 2U;
    const size_t input = workbench_text(out + used, input_limit, w->input, sizeof(w->input));
    used += input;
    memcpy(out + used, separator, sizeof(separator) - 1U);
    used += sizeof(separator) - 1U;
    used += workbench_text(out + used, limit - input, w->output, sizeof(w->output));
    memcpy(out + used, end, sizeof(end));
    return 200;
}

static int request_frame(struct app_remote *s, const char *body, size_t bytes,
    char *response, size_t capacity, uint32_t now, bool stream)
{
    if (!body || !bytes || bytes >= REMOTE_REQUEST_BYTES || memchr(body, 0, bytes))
        return reply(s, response, capacity, 400, "format", now, false);
    cursor_t c = {body, body+bytes};
    word_t op = word(&c);
    if (!s->desired)
        return reply(s, response, capacity, 409, "closed", now, false);
    if (!s->connected)
        return reply(s, response, capacity, 503, "offline", now, false);
    if (equal(op, "pair")) {
        word_t client = word(&c), code = word(&c);
        if (!hex_id(client) || !done(c)) return reply(s, response, capacity, 400, "format", now, false);
        if (s->view.paired && !equal(client, s->client))
            return reply(s, response, capacity, 409, "busy", now, false);
        if ((s->failed_count >= 5 && (uint32_t)(now-s->failed_at) < PAIR_BACKOFF_MS))
            return reply(s, response, capacity, 429, "wait", now, false);
        if (!equal(code, s->code)) {
            if ((uint32_t)(now-s->failed_at) >= PAIR_BACKOFF_MS) s->failed_count = 0;
            s->failed_at = now; ++s->failed_count;
            return reply(s, response, capacity, 403, "code", now, false);
        }
        memcpy(s->client, client.p, client.size); s->client[32] = 0;
        s->view.paired = true; s->last_contact = now;
        return reply(s, response, capacity, 200, "", now, true);
    }
    if (!session_matches(s,&c)) return reply(s, response, capacity, 403, "pair", now, false);
    if (!stream && equal(op, "workbench") && done(c))
        return workbench_snapshot(s, response, capacity);
    if (equal(op, "resume") && done(c)) {
        remote_core_suspend(s);
        s->last_contact = now;
        return reply(s, response, capacity, 200, "", now, false);
    }
#if CONFIG_ESP_WIFI_CSI_ENABLED
    const bool csi_read=equal(op,"csi-status"), csi_start=equal(op,"csi-start");
    const bool csi_mark=equal(op,"csi-mark"), csi_stop=equal(op,"csi-stop");
    if (csi_read || csi_start || csi_mark || csi_stop) {
        uint32_t run=0, value=0, fixed_head=0;
        if ((!csi_read && !number(&c,&run)) ||
            ((csi_start || csi_mark) && !number(&c,&value)) ||
            (csi_start && (!number(&c,&fixed_head) || fixed_head!=1U)) || !done(c))
            return reply(s,response,capacity,400,"format",now,false);
        if (csi_start && (s->ready || s->waiting || s->release_pending || s->motor.enabled || s->safety.armed)) {
            snprintf(response,capacity,"{\"error\":\"csi-motion\"}");
            return 409;
        }
        const app_network_csi_action_t action=csi_start ? APP_NETWORK_CSI_START :
            csi_mark ? APP_NETWORK_CSI_MARK : csi_stop ? APP_NETWORK_CSI_STOP : APP_NETWORK_CSI_READ;
        app_network_csi_status_t v;
        if (!app_network_csi_request(s->network,action,run,value,&v)) {
            snprintf(response,capacity,"{\"error\":\"csi-busy\"}");
            return 409;
        }
        static const char *const phase[]={"idle","pending","active","stopping","frozen","failed"};
        snprintf(response,capacity,"{\"csi\":{\"available\":%s,\"run\":%lu,\"count\":%lu,\"limit\":%lu,"
            "\"remaining_ms\":%lu,\"label\":%u,\"phase\":\"%s\",\"exportable\":%s,\"error\":%ld,\"reason\":\"%s\"}}",
            v.available ? "true" : "false",(unsigned long)v.run,(unsigned long)v.count,
            (unsigned long)v.limit,(unsigned long)v.remaining_ms,v.label,phase[v.state],
            v.exportable ? "true" : "false",(long)v.error,v.reason);
        return 200;
    }
#endif
    const bool radio_status = equal(op, "radio-status"), radio_start = equal(op, "radio-start");
    const bool radio_mark = equal(op, "radio-mark"), radio_stop = equal(op, "radio-stop");
    const bool radio_get = equal(op, "radio-get");
    if (radio_status || radio_start || radio_mark || radio_stop || radio_get) {
        remote_radio_request_t r = {0};
        r.operation = radio_start ? REMOTE_RADIO_START : radio_mark ? REMOTE_RADIO_MARK :
            radio_stop ? REMOTE_RADIO_STOP : radio_get ? REMOTE_RADIO_GET : REMOTE_RADIO_STATUS;
        const bool command_ok = radio_status || radio_get || number(&c, &r.command);
        const bool run_ok = radio_status || number(&c, &r.run);
        const bool arg_ok = (!radio_start && !radio_mark && !radio_get) || number(&c, &r.arg0);
        const bool distance_ok = !radio_mark || number(&c, &r.arg1);
        if (!command_ok || !run_ok || !arg_ok || !distance_ok || !done(c))
            return reply(s, response, capacity, 400, "format", now, false);
        return remote_radio_request(s, &r, response, capacity, now);
    }
    if (equal(op, "status") && done(c)) {
        s->last_contact = now;
        return reply(s, response, capacity, 200, "", now, false);
    }
    const bool journal_get = equal(op, "journal-get"), journal_ack = equal(op, "journal-ack");
    if (journal_get || journal_ack) {
        uint32_t id;
        if (!number(&c, &id) || !done(c))
            return reply(s, response, capacity, 400, "format", now, false);
        const bool ok = journal_get ? remote_journal_read(&s->journal, id, now, response, capacity) :
            remote_journal_ack(&s->journal, id);
        if (!ok) return reply(s, response, capacity, 409, "journal-changed", now, false);
        s->last_contact = now;
        if (journal_ack) remote_core_status(s, response, capacity, "", false);
        return 200;
    }
    const bool ack = equal(op, "photo-ack"), discard = equal(op, "photo-discard");
    if (ack || discard) {
        uint32_t id, crc = 0;
        if (!number(&c, &id) || (ack && !number(&c, &crc)) || !done(c))
            return reply(s, response, capacity, 400, "format", now, false);
        if (!s->photo || id != s->photo_id || (ack && crc != s->photo_crc))
            return reply(s, response, capacity, 409, "photo-changed", now, false);
        free(s->photo); s->photo = NULL; s->photo_size = 0; s->photo_crc = 0; s->photo_activity = 0;
        s->last_contact = now;
        /* Photo acknowledgements do not refresh a motor command ticket. */
        remote_core_status(s, response, capacity, "", false);
        return 200;
    }
    uint32_t seq, epoch, ticket;
    if (!number(&c, &seq) || !number(&c, &epoch) || !number(&c, &ticket))
        return reply(s, response, capacity, 400, "format", now, false);
    const uint32_t delta = (uint32_t)seq-s->sequence;
    if (!seq || !delta || delta >= 0x80000000U)
        return reply(s, response, capacity, 409, "sequence", now, false);
    if (equal(op,"perform")) {
        word_t kind=word(&c), emote={0};
        app_remote_performance_action_t action;
        if (equal(kind,"stop")) action=APP_REMOTE_PERFORM_STOP;
        else if (equal(kind,"prepare")) action=APP_REMOTE_PERFORM_PREPARE;
        else if (equal(kind,"look")) action=APP_REMOTE_PERFORM_LOOK;
        else if (equal(kind,"sway")) action=APP_REMOTE_PERFORM_SWAY;
        else if (equal(kind,"bubble")) action=APP_REMOTE_PERFORM_BUBBLE;
        else if (equal(kind,"peek")) action=APP_REMOTE_PERFORM_PEEK;
        else if (equal(kind,"clear")) action=APP_REMOTE_PERFORM_CLEAR;
        else if (equal(kind,"head-left")) action=APP_REMOTE_PERFORM_HEAD_LEFT;
        else if (equal(kind,"head-center")) action=APP_REMOTE_PERFORM_HEAD_CENTER;
        else if (equal(kind,"head-right")) action=APP_REMOTE_PERFORM_HEAD_RIGHT;
        else if (equal(kind,"follow")) action=APP_REMOTE_PERFORM_FOLLOW;
        else if (equal(kind,"unfollow")) action=APP_REMOTE_PERFORM_UNFOLLOW;
        else if (equal(kind,"camera-bow")) action=APP_REMOTE_PERFORM_CAMERA_BOW;
        else if (equal(kind,"camera-stern")) action=APP_REMOTE_PERFORM_CAMERA_STERN;
        else if (equal(kind,"head-up-positive")) action=APP_REMOTE_PERFORM_HEAD_UP_POSITIVE;
        else if (equal(kind,"head-up-negative")) action=APP_REMOTE_PERFORM_HEAD_UP_NEGATIVE;
        else if (equal(kind,"face")) { action=APP_REMOTE_PERFORM_FACE; emote=word(&c); }
        else return reply(s,response,capacity,400,"format",now,false);
        if (!done(c) || (action==APP_REMOTE_PERFORM_FACE && (!emote.size || emote.size>=24U)))
            return reply(s,response,capacity,400,"format",now,false);
        if (action!=APP_REMOTE_PERFORM_STOP && action!=APP_REMOTE_PERFORM_UNFOLLOW && (!s->has_ticket || ticket!=s->ticket ||
            (uint32_t)(now-s->issued_at)>=1000U))
            return reply(s,response,capacity,409,"stale",now,false);
        if (action!=APP_REMOTE_PERFORM_STOP && action!=APP_REMOTE_PERFORM_UNFOLLOW && (s->performance_pending || !s->performance.available ||
            s->ready || s->waiting || s->release_pending))
            return reply(s,response,capacity,409,"perform-busy",now,false);
        if (++s->performance_sequence==0U) ++s->performance_sequence;
        s->performance_request=(app_remote_performance_request_t){.action=action,
            .sequence=s->performance_sequence,.issued_ms=now};
        if (emote.size) memcpy(s->performance_request.emote,emote.p,emote.size);
        s->performance_pending=true; s->sequence=seq; s->last_contact=now;
        return reply(s,response,capacity,200,"",now,false);
    }
    const bool invite=equal(op,"invite"), schedule=equal(op,"invite-later"), cancel=equal(op,"invite-cancel");
    if (invite || schedule || cancel) {
        uint32_t seconds=0U;
        if ((schedule && (!number(&c,&seconds) || !seconds || seconds>86400U)) || !done(c))
            return reply(s,response,capacity,400,"format",now,false);
        if (!s->has_ticket || ticket!=s->ticket || (uint32_t)(now-s->issued_at)>=1000U)
            return reply(s,response,capacity,409,"stale",now,false);
        if ((invite || schedule) && (s->experience_pending ||
            s->experience.phase==APP_EXPERIENCE_PENDING || s->experience.phase==APP_EXPERIENCE_ACTIVE ||
            s->ready || s->waiting || s->release_pending || s->motor.enabled))
            return reply(s,response,capacity,409,"scene-busy",now,false);
        if (++s->experience_sequence==0U) ++s->experience_sequence;
        s->experience_request=(app_experience_request_t){
            .action=cancel ? APP_EXPERIENCE_CANCEL : schedule ? APP_EXPERIENCE_SCHEDULE : APP_EXPERIENCE_INVITE,
            .sequence=s->experience_sequence,.delay_ms=seconds*1000U};
        s->experience_pending=true; s->sequence=seq; s->last_contact=now;
        ++s->view.accepted;
        return reply(s,response,capacity,200,"",now,false);
    }
    const bool move = equal(op, "move"), prepare = equal(op, "prepare");
    const bool release = equal(op, "release"), stop = equal(op, "stop");
    const bool estop = equal(op, "estop"), clear = equal(op, "clear");
    if (!move && !prepare && !release && !stop && !estop && !clear)
        return reply(s, response, capacity, 400, "operation", now, false);
    app_motor_control_manual_command_t command = {
        .source = APP_MOTOR_CONTROL_SOURCE_PHONE, .epoch = (uint32_t)epoch, .sequence = (uint32_t)seq,
    };
    if (move) for (unsigned i = 0; i < 3; ++i) {
        if (!axis_value(&c, &command.axis[i])) {
            stop_motion(s);
            return reply(s, response, capacity, 400, "axis", now, false);
        }
    }
    if (!done(c)) return reply(s, response, capacity, 400, "format", now, false);
    s->sequence = (uint32_t)seq; s->last_contact = now;
    uint32_t ticket_age=now-s->issued_at;
    bool ticket_known=s->has_ticket && ticket==s->ticket;
    if (stream && (move || prepare || clear) && s->has_ticket) {
        /* Ordered streaming frames may share a recently received ticket while
         * a newer reply is in flight. Its ORIGINAL deadline never moves. */
        for (unsigned i=0;i<REMOTE_TICKET_HISTORY;++i) {
            if (ticket && ticket==s->tickets[i].value) {
                ticket_age=now-s->tickets[i].issued_ms; ticket_known=true; break;
            }
        }
    }
    if ((move || prepare || clear) && (!ticket_known ||
        ticket_age >= APP_REMOTE_WINDOW_MS || (uint32_t)epoch != s->motor.epoch)) {
        stop_motion(s);
        return reply(s, response, capacity, 409, "stale", now, false);
    }
    if (prepare || stop || estop) {
        cancel_performance(s);
        if (++s->experience_sequence==0U) ++s->experience_sequence;
        s->experience_request=(app_experience_request_t){.action=APP_EXPERIENCE_CANCEL,
            .sequence=s->experience_sequence};
        s->experience_pending=true;
    }
    app_motor_control_result_t result = APP_MOTOR_CONTROL_INVALID_STATE;
    if (stop || estop) {
        stop_motion(s);
        result = app_motor_control_post(s->control, estop ? APP_MOTOR_CONTROL_ACTION_ESTOP :
            APP_MOTOR_CONTROL_ACTION_DISARM);
    } else if (clear) {
        stop_motion(s);
        result = app_motor_control_post(s->control, APP_MOTOR_CONTROL_ACTION_CLEAR_ESTOP);
    } else if (prepare && !s->ready && !s->waiting && !s->release_pending && !s->motor.enabled &&
        s->motor.mode == APP_MOTOR_CONTROL_MODE_OFF && !s->motor.fault && !s->safety.emergency_stop_latched) {
        result = app_motor_control_post(s->control, APP_MOTOR_CONTROL_ACTION_REMOTE_PREPARE);
        if (result == APP_MOTOR_CONTROL_OK) {
            s->waiting = true; s->previous_epoch = s->motor.epoch; s->waiting_since = now;
        }
    } else if (release && s->ready && s->motor.source == APP_MOTOR_CONTROL_SOURCE_PHONE) {
        result = app_motor_control_post(s->control, APP_MOTOR_CONTROL_ACTION_REMOTE_RELEASE);
        if (result == APP_MOTOR_CONTROL_OK) {
            s->release_pending = true; s->ready = false; s->previous_epoch = s->motor.epoch;
            s->waiting_since = now;
        }
    } else if (move && s->ready && !s->waiting && !s->release_pending &&
        s->motor.enabled && s->motor.source == APP_MOTOR_CONTROL_SOURCE_PHONE) {
        command.valid_for_ms = (uint16_t)(APP_REMOTE_WINDOW_MS-ticket_age);
        result = app_motor_control_manual_submit(s->control, &command);
    }
    if (result != APP_MOTOR_CONTROL_OK) {
        stop_motion(s);
        return reply(s, response, capacity, 409, "prepare", now, false);
    }
    ++s->view.accepted;
    return reply(s, response, capacity, 200, "", now, false);
}

int remote_core_request(struct app_remote *s, const char *body, size_t bytes,
    char *response, size_t capacity, uint32_t now)
{
    return request_frame(s,body,bytes,response,capacity,now,false);
}
int remote_core_stream_request(struct app_remote *s, const char *body, size_t bytes,
    char *response, size_t capacity, uint32_t now)
{
    return request_frame(s,body,bytes,response,capacity,now,true);
}

int remote_core_photo_read(struct app_remote *s, const char *body, size_t bytes,
    uint8_t *chunk, size_t *length, uint32_t now)
{
    *length = 0;
    if (!body || !bytes || bytes >= REMOTE_REQUEST_BYTES || memchr(body, 0, bytes)) return 400;
    if (!s->desired || !s->connected) return 409;
    cursor_t c = {body, body + bytes};
    if (!equal(word(&c), "photo-get")) return 400;
    if (!session_matches(s, &c)) return 403;
    uint32_t id, offset;
    if (!number(&c, &id) || !number(&c, &offset) || !done(c)) return 400;
    if (s->ready || s->waiting || s->release_pending || s->motor.enabled) return 409;
    if (!s->photo || id != s->photo_id || offset >= s->photo_size) return 409;
    size_t size = s->photo_size - offset;
    if (size > REMOTE_PHOTO_CHUNK) size = REMOTE_PHOTO_CHUNK;
    memcpy(chunk, s->photo + offset, size);
    *length = size;
    s->last_contact = now;
    return 200;
}

bool remote_http_origin(const char *host, const char *origin)
{
    return host && origin && strlen(host) < 64 && !strncmp(origin, "http://", 7) &&
        !strcmp(origin+7, host);
}

#if CONFIG_ESP_WIFI_CSI_ENABLED
int remote_dispatch_csi(struct app_remote *s, const char *body, size_t bytes,
    char *chunk, size_t capacity, size_t *length)
{
    *length=0;
    if (!body || !bytes || bytes>=REMOTE_REQUEST_BYTES || memchr(body,0,bytes)) return 400;
    cursor_t c={body,body+bytes};
    uint32_t run, cursor;
    if (!equal(word(&c),"csi-get")) return 400;
    remote_os_lock(s->os);
    const bool open=s->desired && s->connected;
    const bool matched=open && session_matches(s,&c);
    remote_os_unlock(s->os);
    if (!open) return 409;
    if (!matched) return 403;
    if (!number(&c,&run) || !number(&c,&cursor) || !done(c)) return 400;
    /* Boot/network are immutable while this HTTP handler retains the service. */
    *length=app_network_csi_chunk(s->network,run,cursor,s->boot,chunk,capacity);
    return *length ? 200 : 409;
}
#endif
