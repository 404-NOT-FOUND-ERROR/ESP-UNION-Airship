// SPDX-License-Identifier: Apache-2.0
#include "remote_journal.h"
#include <stdio.h>
#include <string.h>

static bool valid_note(const char *note, size_t *length)
{
    if (!note) return false;
    size_t size = 0U;
    while (size <= APP_ACTIVITY_NOTE_BYTES && note[size]) ++size;
    if (!size || size > APP_ACTIVITY_NOTE_BYTES) return false;
    for (size_t index = 0; index < size;) {
        const unsigned char first = (unsigned char)note[index++];
        if (first >= 0x20U && first <= 0x7eU) continue;
        const unsigned tail = first >= 0xc2U && first <= 0xdfU ? 1U :
            first >= 0xe0U && first <= 0xefU ? 2U :
            first >= 0xf0U && first <= 0xf4U ? 3U : 0U;
        if (!tail || tail > size - index) return false;
        const unsigned char next = (unsigned char)note[index];
        if ((first == 0xe0U && next < 0xa0U) || (first == 0xedU && next > 0x9fU) ||
            (first == 0xf0U && next < 0x90U) || (first == 0xf4U && next > 0x8fU)) return false;
        for (unsigned i = 0U; i < tail; ++i)
            if (((unsigned char)note[index++] & 0xc0U) != 0x80U) return false;
    }
    if (strspn(note, " ") == size) return false;
    *length = size;
    return true;
}

static remote_journal_event_t *append(remote_journal_t *journal, app_activity_action_t action,
    uint32_t now)
{
    const unsigned index = (journal->head + journal->count) % REMOTE_JOURNAL_CAPACITY;
    if (++journal->next_event == 0U) ++journal->next_event;
    remote_journal_event_t *event = &journal->events[index];
    *event = (remote_journal_event_t){.id = journal->next_event, .activity = journal->activity,
        .at = now, .elapsed = now - journal->started, .action = action};
    ++journal->count;
    return event;
}

static bool feedback(char *reply, size_t capacity, bool ok, const char *message)
{
    snprintf(reply, capacity, "%s", message);
    return ok;
}

bool remote_journal_apply(remote_journal_t *journal, app_activity_action_t action,
    uint32_t now, uint32_t turn, const char *note, char *reply, size_t capacity)
{
    const char *sync_first = "待同步的手账已满。请打开配对手机的手账同步，再试一次。";
    switch (action) {
    case APP_ACTIVITY_START:
        if (journal->active) return feedback(reply, capacity, true, "本次活动已经开始，计时继续。");
        if (journal->count + 2U > REMOTE_JOURNAL_CAPACITY)
            return feedback(reply, capacity, false, sync_first);
        if (++journal->activity == 0U) ++journal->activity;
        journal->active = true;
        journal->started = now;
        journal->notes = journal->photos = journal->last_note_turn = 0U;
        journal->last_note[0] = 0;
        (void)append(journal, action, now);
        return feedback(reply, capacity, true, "活动已开始，正在计时。");
    case APP_ACTIVITY_NOTE: {
        if (!journal->active) return feedback(reply, capacity, false, "请先开始活动，再说想记下的话。");
        size_t length;
        if (!valid_note(note, &length))
            return feedback(reply, capacity, false, "请用一句简短的话告诉我想记什么。");
        if (turn && turn == journal->last_note_turn && strcmp(note, journal->last_note) == 0)
            return feedback(reply, capacity, true, "这句话已经记下。");
        /* Reserve the final slot so the current activity can always finish. */
        if (journal->count + 1U >= REMOTE_JOURNAL_CAPACITY)
            return feedback(reply, capacity, false, sync_first);
        remote_journal_event_t *event = append(journal, action, now);
        memcpy(event->note, note, length + 1U);
        memcpy(journal->last_note, note, length + 1U);
        journal->last_note_turn = turn;
        ++journal->notes;
        return feedback(reply, capacity, true, "已经记在这次活动的手账里。");
    }
    case APP_ACTIVITY_FINISH:
        if (!journal->activity)
            return feedback(reply, capacity, false, "还没有开始活动。");
        if (journal->active) {
            journal->finished_ms = now - journal->started;
            (void)append(journal, action, now);
            journal->active = false;
        }
        snprintf(reply, capacity, "活动已结束，用时 %lu 秒，记下 %lu 句，拍了 %lu 张照片。%s%s",
            (unsigned long)(journal->finished_ms / 1000U), (unsigned long)journal->notes,
            (unsigned long)journal->photos, journal->notes ? "最后一条原话是：" : "",
            journal->last_note);
        return true;
    }
    return feedback(reply, capacity, false, "请选择开始、记一句或结束活动。");
}

uint32_t remote_journal_pending(const remote_journal_t *journal)
{
    return journal->count ? journal->events[journal->head].id : 0U;
}

bool remote_journal_read(const remote_journal_t *journal, uint32_t id, uint32_t now,
    char *reply, size_t capacity)
{
    if (!id || id != remote_journal_pending(journal)) return false;
    const remote_journal_event_t *event = &journal->events[journal->head];
    const char *kind = event->action == APP_ACTIVITY_START ? "start" :
        event->action == APP_ACTIVITY_FINISH ? "finish" : "note";
    const int prefix = snprintf(reply, capacity,
        "{\"id\":%lu,\"activity\":%lu,\"kind\":\"%s\",\"age_ms\":%lu,\"elapsed_ms\":%lu,\"note\":\"",
        (unsigned long)id, (unsigned long)event->activity, kind,
        (unsigned long)(now - event->at), (unsigned long)event->elapsed);
    if (prefix < 0 || (size_t)prefix >= capacity) return false;
    size_t index = (size_t)prefix;
    for (const char *p = event->note; *p; ++p) {
        if (capacity - index < 6U) return false;
        if (*p == '"' || *p == '\\') reply[index++] = '\\';
        reply[index++] = *p;
    }
    if (capacity - index < 3U) return false;
    memcpy(reply + index, "\"}", 3U);
    return true;
}

bool remote_journal_ack(remote_journal_t *journal, uint32_t id)
{
    if (!id || id != remote_journal_pending(journal)) return false;
    memset(&journal->events[journal->head], 0, sizeof(journal->events[0]));
    journal->head = (journal->head + 1U) % REMOTE_JOURNAL_CAPACITY;
    --journal->count;
    return true;
}
