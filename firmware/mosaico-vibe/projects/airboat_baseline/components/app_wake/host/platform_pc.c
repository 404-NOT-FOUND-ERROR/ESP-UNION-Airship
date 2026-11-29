// SPDX-License-Identifier: Apache-2.0
#include "app_wake.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
struct app_wake { unsigned last_token; };
static unsigned fixture_token(void);
bool app_wake_create(app_wake_handle_t *out)
{
    if (!out || *out) return false;
    *out = calloc(1U, sizeof(**out));
    if (*out) (*out)->last_token = fixture_token();
    return *out != NULL;
}
static unsigned fixture_token(void)
{
    const char *path = getenv("AIRBOAT_WAKE_FIXTURE_FILE");
    if (!path) return 0U;
    FILE *f = fopen(path, "rb");
    if (!f) return 0U;
    unsigned token = 0U;
    if (fscanf(f, "%u", &token) != 1) token = 0U;
    fclose(f);
    return token;
}
bool app_wake_reset(app_wake_handle_t s)
{
    if (!s) return false;
    s->last_token = fixture_token();
    return true;
}
int app_wake_detect(app_wake_handle_t s, int16_t *pcm, size_t samples, uint32_t *elapsed_us)
{
    if (!s || !pcm || samples != APP_WAKE_SAMPLES || !elapsed_us) return -1;
    *elapsed_us = 1U;
    const unsigned token = fixture_token();
    if (token == 0U || token == s->last_token) return 0;
    s->last_token = token;
    return 1; /* Explicit event fixture, never a real speech-recognition claim. */
}
void app_wake_destroy(app_wake_handle_t *s) { if (s) { free(*s); *s = NULL; } }
