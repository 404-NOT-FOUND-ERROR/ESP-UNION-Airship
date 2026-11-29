// SPDX-License-Identifier: Apache-2.0
#include "remote_journal.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static remote_journal_t journal;
static char reply[1024];

static bool apply(app_activity_action_t action, uint32_t now, const char *note)
{
    return remote_journal_apply(&journal, action, now, 77U, note, reply, sizeof(reply));
}

int main(void)
{
    assert(!apply(APP_ACTIVITY_NOTE, 0, "先记一句"));
    assert(!apply(APP_ACTIVITY_FINISH, 0, NULL));
    assert(apply(APP_ACTIVITY_START, UINT32_MAX - 999U, NULL));
    assert(apply(APP_ACTIVITY_START, UINT32_MAX - 100U, NULL));
    assert(journal.activity == 1U && journal.count == 1U);
    assert(apply(APP_ACTIVITY_NOTE, 400U, "公园里的 \"小花\" 和 \\ 绿树"));
    assert(apply(APP_ACTIVITY_NOTE, 500U, "公园里的 \"小花\" 和 \\ 绿树"));
    assert(journal.count == 2U && journal.notes == 1U);
    assert(!apply(APP_ACTIVITY_NOTE, 600U, "\xe0\x80\x80"));
    assert(!apply(APP_ACTIVITY_NOTE, 600U, "不完整\xe4\xb8"));
    assert(!apply(APP_ACTIVITY_NOTE, 600U, "一行\n两行"));
    assert(!apply(APP_ACTIVITY_NOTE, 600U, "   "));
    assert(apply(APP_ACTIVITY_FINISH, 1000U, NULL));
    assert(journal.finished_ms == 2000U && journal.count == 3U);
    assert(apply(APP_ACTIVITY_FINISH, 2000U, NULL));
    assert(journal.finished_ms == 2000U && journal.count == 3U);
    assert(!remote_journal_ack(&journal, 0U));
    assert(!remote_journal_ack(&journal, 2U));
    assert(remote_journal_ack(&journal, 1U));
    assert(remote_journal_read(&journal, 2U, 2000U, reply, sizeof(reply)));
    assert(strstr(reply, "\\\"小花\\\"") && strstr(reply, "\\\\ 绿树"));
    assert(strstr(reply, "\"elapsed_ms\":1400"));
    assert(!remote_journal_read(&journal, 2U, 2000U, reply, 8U));
    for (unsigned i = 0; i < 12U; ++i) {
        assert(apply(APP_ACTIVITY_START, 3000U + i * 100U, NULL));
        assert(apply(APP_ACTIVITY_FINISH, 3100U + i * 100U, NULL));
        while (journal.count > 4U)
            assert(remote_journal_ack(&journal, remote_journal_pending(&journal)));
    }
    memset(&journal, 0, sizeof(journal));
    assert(apply(APP_ACTIVITY_START, 0, NULL));
    for (unsigned i = 0U; i < REMOTE_JOURNAL_CAPACITY - 2U; ++i) {
        char text[24];
        snprintf(text, sizeof(text), "note %u", i);
        assert(apply(APP_ACTIVITY_NOTE, i * 100U, text));
    }
    assert(!apply(APP_ACTIVITY_NOTE, 2000U, "full"));
    assert(apply(APP_ACTIVITY_FINISH, 3000U, NULL));
    assert(journal.count == REMOTE_JOURNAL_CAPACITY);
    assert(!apply(APP_ACTIVITY_START, 4000U, NULL));
    assert(journal.activity == 1U);
    assert(remote_journal_ack(&journal, 1U));
    assert(!apply(APP_ACTIVITY_START, 4000U, NULL));
    assert(remote_journal_ack(&journal, 2U));
    assert(apply(APP_ACTIVITY_START, 4000U, NULL));
    puts("journal: factual duration, ordered ACK, UTF-8, escaping, retry and reserved finish capacity passed");
    return 0;
}
