// SPDX-License-Identifier: Apache-2.0
#include "app_follow_source.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app_airboat_clock.h"

#define SIM_PERSON_VISIBLE_FRAMES 12U
#define SIM_PERSON_MISSING_FRAMES 4U
#define SIM_PERSON_PHASE_FRAMES (SIM_PERSON_VISIBLE_FRAMES + SIM_PERSON_MISSING_FRAMES)
#define SIM_STALE_TEST_EPOCH 3U
#define SIM_STALE_TEST_SEQUENCE 6U
#define SIM_STALE_TEST_DURATION_MS 1000

struct app_vision {
    app_vision_config_t config;
    app_vision_result_t result;
    uint16_t pixels[APP_VISION_PREVIEW_SLOTS][APP_VISION_PREVIEW_WIDTH * APP_VISION_PREVIEW_HEIGHT];
    bool held[APP_VISION_PREVIEW_SLOTS];
    bool stopped;
    bool stalled;
    int64_t last_ms;
    int64_t resume_after_ms;
    const char *fixture_path;
};
static struct app_vision *active_camera;
static esp_err_t synthetic_frame(struct app_vision *source, app_vision_preview_t *out);

static void render_synthetic(struct app_vision *source, unsigned slot)
{
    uint16_t *pixels = source->pixels[slot];
    for (unsigned y = 0U; y < APP_VISION_PREVIEW_HEIGHT; ++y) {
        for (unsigned x = 0U; x < APP_VISION_PREVIEW_WIDTH; ++x) {
            // Edge landmarks make an unintended center crop visible in captures.
            pixels[y * APP_VISION_PREVIEW_WIDTH + x] =
                x < 12U ? 0x07ffU : x >= APP_VISION_PREVIEW_WIDTH - 12U ? 0xf81fU :
                y > 240U ? 0x4a69U : 0x94b1U;
        }
    }
    for (unsigned i = 0U; i < source->result.box_count; ++i) {
        const app_person_detect_box_t *box = &source->result.boxes[i];
        const int x1 = box->x1, x2 = box->x2;
        const int y1 = box->y1, y2 = box->y2;
        const int cx = (x1 + x2) / 2;
        for (int y = y1 + 3; y < y2 - 3; ++y) {
            for (int x = x1 + 3; x < x2 - 3; ++x) {
                const bool head = y < y1 + 24 && abs(x - cx) < 9;
                const bool body = y >= y1 + 26 && y < y2 - 38;
                const bool legs = y >= y2 - 38 && abs(x - cx) > 3;
                if (head || body || legs) pixels[y * APP_VISION_PREVIEW_WIDTH + x] =
                    head ? 0xd58eU : (i == 0U ? 0x21ccU : 0xa3a6U);
            }
        }
    }
}

esp_err_t app_vision_start(const app_vision_config_t *config, app_vision_handle_t *out)
{
    if (config == NULL || out == NULL || *out != NULL) return ESP_ERR_INVALID_ARG;
    if (active_camera) return ESP_ERR_NOT_FINISHED;
    struct app_vision *source = calloc(1U, sizeof(*source));
    if (source == NULL) return ESP_ERR_NO_MEM;
    source->config = *config;
    source->fixture_path = getenv(config->background ?
        "AIRBOAT_BACKGROUND_FIXTURE_FILE" : "AIRBOAT_PERSON_FIXTURE_FILE");
    active_camera = source;
    *out = source;
    fprintf(stderr, "synthetic_camera: opened epoch=%u\n", config->camera_epoch);
    fprintf(stderr, "synthetic_camera_mode: %s\n", config->background ? "background" : "preview");
    return ESP_OK;
}

esp_err_t app_follow_source_start(uint32_t epoch, bool preview, app_vision_handle_t *out)
{
    if (!preview && !getenv("AIRBOAT_BACKGROUND_FIXTURE_FILE")) return ESP_ERR_NOT_SUPPORTED;
    const app_vision_config_t config = {.camera_epoch = epoch, .enable_preview = preview, .background = !preview};
    return app_vision_start(&config, out);
}

esp_err_t app_vision_read(app_vision_handle_t source, uint32_t age,
                         app_vision_snapshot_t *out, bool *fresh)
{
    if (source == NULL || out == NULL || fresh == NULL) return ESP_ERR_INVALID_ARG;
    if (source->config.background) (void)synthetic_frame(source, NULL);
    *out = (app_vision_snapshot_t) {
        .state = source->stopped ? APP_VISION_STOPPED : APP_VISION_RUNNING,
        .processed_frames = source->result.sequence, .latest = source->result,
    };
    *fresh = !source->stopped && source->result.sequence &&
        app_airboat_clock_now_ms64() - source->result.acquired_after_us / 1000 <= age;
    return ESP_OK;
}

esp_err_t app_vision_acquire_preview(app_vision_handle_t source, app_vision_preview_t *out)
{
    if (source == NULL || out == NULL) return ESP_ERR_INVALID_ARG;
    return synthetic_frame(source, out);
}

static esp_err_t synthetic_frame(struct app_vision *source, app_vision_preview_t *out)
{
    const int64_t now = app_airboat_clock_now_ms64();
    unsigned period = source->config.background ? 250U : APP_VISION_FRAME_PERIOD_MS;
    unsigned capture_age = 100U;
    if (source->stopped) return ESP_ERR_NOT_FOUND;
    char fixture[16] = "cycle";
    int cx=90,cy=160,bw=40,bh=120;
    if (source->fixture_path != NULL) {
        FILE *input = fopen(source->fixture_path, "r");
        if (input == NULL) return ESP_ERR_INVALID_STATE;
        const int fields = fscanf(input, "%15s", fixture);
        if(fields==1 && strcmp(fixture,"follow")==0 &&
            fscanf(input,"%d %d %d %d",&cx,&cy,&bw,&bh)!=4){fclose(input);return ESP_ERR_INVALID_ARG;}
        fclose(input);
        if (fields != 1) return ESP_ERR_INVALID_STATE;
        if (strcmp(fixture, "stall") == 0) return ESP_ERR_NOT_FOUND;
    }
    /* Replay measured full-frame timing without changing preview fixtures. */
    if (source->config.background && strncmp(fixture, "slow_", 5) == 0) {
        period = 750U;
        capture_age = 1450U;
        memmove(fixture, fixture + 5, strlen(fixture + 5) + 1U);
    }
    if (now - source->last_ms < period) return ESP_ERR_NOT_FOUND;
    if (source->fixture_path == NULL && source->config.camera_epoch == SIM_STALE_TEST_EPOCH &&
        source->result.sequence == SIM_STALE_TEST_SEQUENCE && !source->stalled) {
        source->stalled = true;
        source->resume_after_ms = now + SIM_STALE_TEST_DURATION_MS;
        fprintf(stderr, "synthetic_camera: stalled epoch=%u sequence=%u\n",
                source->config.camera_epoch, source->result.sequence);
    }
    if (now < source->resume_after_ms) return ESP_ERR_NOT_FOUND;
    unsigned slot;
    for (slot = 0U; slot < APP_VISION_PREVIEW_SLOTS && source->held[slot]; ++slot) { }
    if (slot == APP_VISION_PREVIEW_SLOTS) return ESP_ERR_NOT_FOUND;
    const unsigned phase = source->result.sequence % SIM_PERSON_PHASE_FRAMES;
    // Keep target loss and reselection quick and repeatable in the desktop simulator.
    source->result.camera_epoch = source->config.camera_epoch;
    ++source->result.sequence;
    source->result.acquired_after_us = (now - capture_age) * 1000;
    source->result.completed_us = now * 1000;
    source->result.width = APP_VISION_PREVIEW_WIDTH;
    source->result.height = APP_VISION_PREVIEW_HEIGHT;
    source->result.rotation_ccw_degrees = 90U;
    source->result.box_count = phase >= SIM_PERSON_VISIBLE_FRAMES ? 0U : 2U;
    const int offset = (int)(source->result.sequence % 5U) - 2;
    source->result.boxes[0] = (app_person_detect_box_t) {22 + offset, 45, 72 + offset, 260, 0.91f};
    source->result.boxes[1] = (app_person_detect_box_t) {102, 55, 152, 275, 0.88f};
    if (source->fixture_path != NULL) {
        source->result.box_count = strcmp(fixture, "missing") == 0 ? 0U : 2U;
        if (strcmp(fixture,"follow")==0) {
            if(bw<2 || bh<2 || cx-bw/2<0 || cy-bh/2<0 ||
                cx+bw/2>APP_VISION_PREVIEW_WIDTH || cy+bh/2>APP_VISION_PREVIEW_HEIGHT)
                return ESP_ERR_INVALID_ARG;
            source->result.box_count=1;
            source->result.boxes[0]=(app_person_detect_box_t){cx-bw/2,cy-bh/2,cx+bw/2,cy+bh/2,.95f};
        } else if (strcmp(fixture, "ambiguous") == 0) {
            source->result.boxes[1] = (app_person_detect_box_t) {27, 45, 77, 260, 0.88f};
        } else if (strcmp(fixture, "shifted") == 0) {
            source->result.boxes[0] = (app_person_detect_box_t) {32, 47, 82, 263, 0.91f};
        } else if (strcmp(fixture, "missing") != 0 && strcmp(fixture, "visible") != 0) {
            return ESP_ERR_INVALID_ARG;
        }
    }
    if (out) {
        render_synthetic(source, slot);
        source->held[slot] = true;
        *out = (app_vision_preview_t) {.pixels = source->pixels[slot], .result = source->result, .slot = (uint8_t)slot};
    }
    source->last_ms = now;
    return ESP_OK;
}

esp_err_t app_vision_release_preview(app_vision_handle_t source, const app_vision_preview_t *frame)
{
    if (source == NULL || frame == NULL || frame->slot >= APP_VISION_PREVIEW_SLOTS ||
        !source->held[frame->slot] || frame->pixels != source->pixels[frame->slot]) return ESP_ERR_INVALID_STATE;
    source->held[frame->slot] = false;
    return ESP_OK;
}

esp_err_t app_vision_stop(app_vision_handle_t source, uint32_t timeout_ms)
{
    (void)timeout_ms;
    if (source == NULL) return ESP_ERR_INVALID_ARG;
    source->stopped = true;
    return ESP_OK;
}

esp_err_t app_vision_destroy(app_vision_handle_t *source)
{
    if (source == NULL) return ESP_ERR_INVALID_ARG;
    if (*source == NULL) return ESP_OK;
    if (!(*source)->stopped || (*source)->held[0] || (*source)->held[1]) return ESP_ERR_INVALID_STATE;
    fprintf(stderr, "synthetic_camera: closed epoch=%u frames=%u leases=0\n",
            (*source)->config.camera_epoch, (*source)->result.sequence);
    free(*source);
    active_camera = NULL;
    *source = NULL;
    return ESP_OK;
}
