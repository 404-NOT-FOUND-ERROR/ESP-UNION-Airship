// SPDX-License-Identifier: Apache-2.0
#include "session_dialogue.h"
#include <string.h>

static size_t utf8_length(const unsigned char *p)
{
    if (*p < 0x80U) return 1U;
    size_t n = *p >= 0xC2U && *p <= 0xDFU ? 2U :
        *p >= 0xE0U && *p <= 0xEFU ? 3U : *p >= 0xF0U && *p <= 0xF4U ? 4U : 0U;
    for (size_t i = 1U; i < n; ++i) if ((p[i] & 0xC0U) != 0x80U) return 0U;
    if ((n == 3U && ((*p == 0xE0U && p[1] < 0xA0U) || (*p == 0xEDU && p[1] >= 0xA0U))) ||
        (n == 4U && ((*p == 0xF0U && p[1] < 0x90U) || (*p == 0xF4U && p[1] >= 0x90U)))) return 0U;
    return n;
}

bool session_dialogue_copy(char *out, size_t size, const char *text)
{
    if (!out || !size) return false;
    if (!text) text = "";
    size_t used = 0U;
    const unsigned char *p = (const unsigned char *)text;
    const size_t limit = size > 4U ? size - 4U : size - 1U;
    while (*p) {
        const size_t n = utf8_length(p);
        const size_t bytes = n ? n : 1U;
        if (used + bytes > limit) break;
        if (n) memcpy(out + used, p, n);
        else out[used] = '?';
        used += bytes; p += bytes;
    }
    const bool truncated = *p != 0U;
    if (truncated && size > 4U) { memcpy(out + used, "...", 3U); used += 3U; }
    out[used] = '\0';
    return truncated;
}

void session_dialogue_reset(session_dialogue_t *s, uint32_t generation)
{
    const uint32_t revision = s->view.revision + 1U;
    memset(s, 0, sizeof(*s));
    s->view.generation = generation; s->view.revision = revision;
    s->view.next_sentence_packet = UINT32_MAX;
    strcpy(s->pending_emotion, "neutral"); strcpy(s->view.emotion, "neutral");
}

void session_dialogue_user(session_dialogue_t *s, const char *text)
{
    if (!text || !text[0]) return;
    s->view.truncated_texts += session_dialogue_copy(s->view.user, sizeof(s->view.user), text);
    ++s->view.revision;
}

static session_dialogue_cue_t *reserve(session_dialogue_t *s, uint32_t packets)
{
    if (s->count == SESSION_DIALOGUE_CUES) { ++s->view.dropped_cues; return NULL; }
    session_dialogue_cue_t *cue = &s->cues[(s->head + s->count) % SESSION_DIALOGUE_CUES];
    memset(cue, 0, sizeof(*cue));
    cue->packet = packets - s->packet_base;
    memcpy(cue->emotion, s->pending_emotion, sizeof(cue->emotion));
    cue->emotion_sequence = s->emotion_serial;
    ++s->count;
    return cue;
}

void session_dialogue_emotion(session_dialogue_t *s, uint32_t packets, const char *emotion)
{
    if (!emotion || !emotion[0]) return;
    (void)session_dialogue_copy(s->pending_emotion, sizeof(s->pending_emotion), emotion);
    ++s->emotion_serial;
    if (s->started) (void)reserve(s, packets);
}

void session_dialogue_start(session_dialogue_t *s, uint32_t packets)
{
    if (s->started) return;
    s->started = true; s->packet_base = packets;
}

void session_dialogue_sentence(session_dialogue_t *s, uint32_t packets, const char *text)
{
    if (!s->started || !text || !text[0]) return;
    session_dialogue_cue_t *cue = reserve(s, packets);
    if (!cue) return; /* Presentation pressure never aborts audio. */
    cue->sentence = ++s->serial;
    s->view.truncated_texts += session_dialogue_copy(cue->text, sizeof(cue->text), text);
}

void session_dialogue_present(session_dialogue_t *s, uint32_t generation,
    uint32_t played_samples, uint32_t sample_rate, uint32_t frame_ms, bool playing)
{
    if (s->view.generation != generation || !s->started || !sample_rate || !frame_ms) return;
    const bool audible = playing && played_samples > 0U;
    if (s->view.speaking != audible) { s->view.speaking = audible; ++s->view.revision; }
    if (!audible) return;
    const uint64_t frame_samples = (uint64_t)sample_rate * frame_ms / 1000U;
    while (s->count) {
        const session_dialogue_cue_t *cue = &s->cues[s->head];
        /* Strict > keeps a new sentence behind its first played sample. */
        if ((uint64_t)cue->packet * frame_samples >= played_samples) break;
        if (cue->sentence) {
            memcpy(s->view.assistant, cue->text, sizeof(s->view.assistant));
            s->view.sentence = cue->sentence; s->view.sentence_packet = cue->packet;
        }
        memcpy(s->view.emotion, cue->emotion, sizeof(s->view.emotion));
        s->view.emotion_sequence = cue->emotion_sequence;
        s->head = (s->head + 1U) % SESSION_DIALOGUE_CUES; --s->count;
        ++s->view.revision;
    }
    uint32_t next = UINT32_MAX;
    for (unsigned i = 0U; i < s->count; ++i) {
        const session_dialogue_cue_t *cue = &s->cues[(s->head + i) % SESSION_DIALOGUE_CUES];
        if (cue->sentence) { next = cue->packet; break; }
    }
    if (next != s->view.next_sentence_packet) { s->view.next_sentence_packet = next; ++s->view.revision; }
}
