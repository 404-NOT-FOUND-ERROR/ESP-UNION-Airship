// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "app_activity.h"

#define REMOTE_JOURNAL_CAPACITY 16U

typedef struct {
    uint32_t id, activity, at, elapsed;
    app_activity_action_t action;
    char note[APP_ACTIVITY_NOTE_BYTES + 1U];
} remote_journal_event_t;

/* Accessed only while the remote service mutex is held. */
typedef struct {
    remote_journal_event_t events[REMOTE_JOURNAL_CAPACITY];
    uint32_t activity, started, finished_ms, next_event, last_note_turn;
    uint32_t notes, photos;
    unsigned head, count;
    bool active;
    char last_note[APP_ACTIVITY_NOTE_BYTES + 1U];
} remote_journal_t;

bool remote_journal_apply(remote_journal_t *journal, app_activity_action_t action,
    uint32_t now, uint32_t turn, const char *note, char *reply, size_t capacity);
uint32_t remote_journal_pending(const remote_journal_t *journal);
bool remote_journal_read(const remote_journal_t *journal, uint32_t id, uint32_t now,
    char *reply, size_t capacity);
bool remote_journal_ack(remote_journal_t *journal, uint32_t id);
