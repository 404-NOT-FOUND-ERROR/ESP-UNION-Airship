// SPDX-License-Identifier: Apache-2.0
#include "dialogue_layout.h"
#include <string.h>
#include "dialogue_charset.h"

static bool supported(uint32_t cp)
{
    if (cp < 128U) return true;
    size_t lo = 0U, hi = sizeof(dialogue_codepoints) / sizeof(dialogue_codepoints[0]);
    while (lo < hi) {
        const size_t mid = lo + (hi - lo) / 2U;
        if (dialogue_codepoints[mid] == cp) return true;
        if (dialogue_codepoints[mid] < cp) lo = mid + 1U; else hi = mid;
    }
    return false;
}

static size_t codepoint(const unsigned char *p, uint32_t *value)
{
    const size_t n = *p < 0x80U ? 1U : *p < 0xE0U ? 2U : *p < 0xF0U ? 3U : 4U;
    *value = *p & (n == 1U ? 0x7FU : n == 2U ? 0x1FU : n == 3U ? 0x0FU : 0x07U);
    for (size_t i = 1U; i < n; ++i) *value = (*value << 6U) | (p[i] & 0x3FU);
    return n;
}

static uint16_t wrap(const char *text, uint16_t page, dialogue_layout_t *s)
{
    const unsigned char *p = (const unsigned char *)text;
    uint16_t row = 0U;
    unsigned cells = 0U;
    size_t used = 0U;
    while (*p) {
        uint32_t cp;
        const size_t n = codepoint(p, &cp);
        const bool available = supported(cp);
        const unsigned width = cp < 128U && !strchr("MWmw@%&ABCDEFGHIJKLMNOPQRSTUVWXYZ", (int)cp) ? 1U : 2U;
        if (cp == '\r') { p += n; continue; }
        if (cp == '\n' || cells + width > DIALOGUE_LINE_CELLS) {
            ++row; cells = 0U; used = 0U;
            if (cp == '\n') { p += n; continue; }
        }
        if (row / 2U == page) {
            char *line = s->line[row % 2U];
            const size_t bytes = available ? n : 1U;
            if (used + bytes < DIALOGUE_LINE_BYTES) {
                if (available) memcpy(line + used, p, n); else line[used] = '?';
                used += bytes; line[used] = '\0';
            }
        }
        cells += width; p += n;
    }
    return text[0] ? row / 2U + 1U : 0U;
}

void dialogue_layout_update(dialogue_layout_t *s, const app_xiaozhi_snapshot_t *voice,
    const app_xiaozhi_dialogue_t *text, uint32_t now_ms)
{
    const bool changed = s->generation != voice->voice_generation;
    if (changed) { memset(s, 0, sizeof(*s)); s->generation = voice->voice_generation; }
    s->line[0][0] = s->line[1][0] = '\0'; s->visible = false;
    strcpy(s->emotion, "idle");
    if (text->generation != voice->voice_generation || !text->generation) return;
    const bool reply = (voice->voice_state == APP_XIAOZHI_VOICE_SPEAKING ||
        voice->voice_state == APP_XIAOZHI_VOICE_DRAINING) && text->speaking;
    const bool recognized = voice->voice_state == APP_XIAOZHI_VOICE_THINKING ||
        voice->voice_state == APP_XIAOZHI_VOICE_SENDING;
    const char *content = reply ? text->assistant : recognized ? text->user : "";
    if (!content[0]) return;
    if (reply) memcpy(s->emotion, text->emotion, sizeof(s->emotion));
    if (s->sentence != (reply ? text->sentence : 0U)) {
        s->page = 0U; s->sentence = reply ? text->sentence : 0U;
    }
    s->pages = wrap(content, UINT16_MAX, s);
    uint32_t age;
    if (reply) {
        const uint64_t start = (uint64_t)text->sentence_packet * voice->sample_rate * voice->frame_ms / 1000U;
        age = voice->sample_rate && voice->played_samples > start ?
            (uint32_t)((voice->played_samples - start) * 1000U / voice->sample_rate) : 0U;
    } else {
        if (!s->user_started_ms) s->user_started_ms = now_ms;
        age = now_ms - s->user_started_ms;
    }
    uint16_t page = (uint16_t)(age / DIALOGUE_PAGE_MS);
    if (reply && text->next_sentence_packet != UINT32_MAX && text->next_sentence_packet > text->sentence_packet) {
        const uint32_t duration = (text->next_sentence_packet - text->sentence_packet) * voice->frame_ms;
        page = duration ? (uint16_t)((uint64_t)age * s->pages / duration) : 0U;
    }
    if (page >= s->pages) page = s->pages - 1U;
    if (page > s->page) s->page = page; /* Late cue metadata cannot move the page backwards. */
    (void)wrap(content, s->page, s);
    s->visible = true;
}
