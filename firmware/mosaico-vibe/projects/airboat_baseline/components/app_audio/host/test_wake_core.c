// SPDX-License-Identifier: Apache-2.0
#include "app_audio_wake_core.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static app_audio_wake_core_t owner;
static unsigned begins, ends, detects, resets, creates;
static size_t transfer = APP_WAKE_SAMPLES;
static bool opened, matched, close_error, read_error, bad_count, reset_error, create_error;
struct app_wake { int unused; };
static struct app_wake model;
bool app_wake_create(app_wake_handle_t *out)
{ assert(out && !*out); ++creates; if (create_error) return false; *out = &model; return true; }
bool app_wake_reset(app_wake_handle_t s) { assert(s == &model); ++resets; return !reset_error; }
void app_wake_destroy(app_wake_handle_t *s) { *s = NULL; }
int app_wake_detect(app_wake_handle_t s, int16_t *pcm, size_t count, uint32_t *us)
{
    assert(s == &model && pcm && count == APP_WAKE_SAMPLES && opened);
    ++detects; *us = 123U; return matched ? 1 : 0;
}
static app_audio_result_t begin(void *ctx, bool playback, uint32_t rate)
{ (void)ctx; assert(!opened && !playback && rate == 16000U); opened = true; ++begins; return APP_AUDIO_OK; }
static app_audio_result_t read_pcm(void *ctx, int16_t *pcm, size_t count, size_t *done)
{
    (void)ctx; assert(opened);
    if (read_error) return APP_AUDIO_IO_ERROR;
    *done = transfer < count ? transfer : count;
    memset(pcm, 0, *done * sizeof(*pcm));
    if (bad_count) *done = count + 1U;
    return transfer < count ? APP_AUDIO_TIMEOUT : APP_AUDIO_OK;
}
static app_audio_result_t end(void *ctx)
{ (void)ctx; assert(opened); if (close_error) return APP_AUDIO_IO_ERROR; opened = false; ++ends; return APP_AUDIO_OK; }
static const app_audio_io_t io = {.begin_rate = begin, .read = read_pcm, .end = end};
static void fresh(void)
{
    if (opened) { close_error = false; assert(app_audio_wake_core_close(&owner, &io, NULL) == APP_AUDIO_OK); }
    memset(&owner, 0, sizeof(owner));
    begins = ends = detects = resets = creates = 0U;
    opened = matched = close_error = read_error = bad_count = reset_error = create_error = false;
    transfer = APP_WAKE_SAMPLES;
}
int main(void)
{
    fresh(); transfer = 160U;
    for (unsigned i = 0; i < 3U; ++i) {
        assert(app_audio_wake_core_step(&owner, &io, NULL, 1U, 100U + i)); assert(detects == 0U);
    }
    matched = true;
    assert(app_audio_wake_core_step(&owner, &io, NULL, 1U, 104U));
    assert(detects == 1U && owner.snapshot.state == APP_AUDIO_WAKE_DETECTED && !opened && ends == 1U);
    assert(owner.snapshot.short_reads == 3U && owner.snapshot.max_detect_us == 123U);
    (void)app_audio_wake_core_step(&owner, &io, NULL, 1U, 105U);
    assert(detects == 1U && owner.snapshot.detections == 1U);
    matched = false;
    (void)app_audio_wake_core_step(&owner, &io, NULL, 2U, 200U);
    assert(opened && resets == 1U && creates == 1U && owner.snapshot.state == APP_AUDIO_WAKE_LISTENING);
    reset_error = true;
    (void)app_audio_wake_core_step(&owner, &io, NULL, 3U, 300U);
    assert(!opened && resets == 2U && begins == 2U && detects == 1U);
    assert(owner.snapshot.state == APP_AUDIO_WAKE_ERROR && owner.snapshot.error == APP_AUDIO_NO_MEMORY);
    assert(owner.snapshot.detections == 1U);
    (void)app_audio_wake_core_step(&owner, &io, NULL, 3U, 301U);
    assert(!opened && resets == 2U && begins == 2U);
    reset_error = false;
    (void)app_audio_wake_core_step(&owner, &io, NULL, 4U, 400U);
    assert(opened && resets == 3U && creates == 1U && begins == 3U);
    assert(owner.snapshot.state == APP_AUDIO_WAKE_LISTENING && owner.snapshot.error == APP_AUDIO_OK);
    for (unsigned i = 0U; i < 20U; ++i)
        (void)app_audio_wake_core_step(&owner, &io, NULL, 5U + i, 500U + i);
    assert(opened && resets == 23U && creates == 1U && begins == 23U && ends == 22U);
    fresh(); create_error = true;
    (void)app_audio_wake_core_step(&owner, &io, NULL, 1U, 10U);
    assert(!opened && creates == 1U && resets == 0U && begins == 0U && detects == 0U);
    assert(owner.snapshot.state == APP_AUDIO_WAKE_ERROR && owner.snapshot.error == APP_AUDIO_NO_MEMORY);
    fresh(); transfer = 0U;
    (void)app_audio_wake_core_step(&owner, &io, NULL, 1U, UINT32_MAX - 100U);
    (void)app_audio_wake_core_step(&owner, &io, NULL, 1U, 148U);
    assert(opened);
    (void)app_audio_wake_core_step(&owner, &io, NULL, 1U, 149U);
    assert(!opened && owner.snapshot.error == APP_AUDIO_TIMEOUT);
    fresh(); read_error = true;
    (void)app_audio_wake_core_step(&owner, &io, NULL, 1U, 10U);
    assert(!opened && owner.snapshot.state == APP_AUDIO_WAKE_ERROR && detects == 0U);
    fresh(); bad_count = true;
    (void)app_audio_wake_core_step(&owner, &io, NULL, 1U, 10U);
    assert(!opened && owner.snapshot.error == APP_AUDIO_IO_ERROR);
    fresh(); close_error = matched = true;
    (void)app_audio_wake_core_step(&owner, &io, NULL, 1U, 10U);
    assert(opened && owner.snapshot.state == APP_AUDIO_WAKE_ERROR && owner.snapshot.detections == 0U);
    close_error = false; assert(app_audio_wake_core_close(&owner, &io, NULL) == APP_AUDIO_OK);
    fresh();
    puts("wake core: partial PCM/timeout samples, exact blocks, one-shot, fresh detector windows, create/reset failure and retry, repeated windows, wrap deadline, I/O error, oversized transfer and failed-close ownership passed");
}
