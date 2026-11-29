// SPDX-License-Identifier: Apache-2.0
#include "fixture.h"
#include "app_expression_player.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#define RASTER_SIDE 240U

static uint64_t raster_hash(const uint16_t *pixels)
{
    uint64_t hash = UINT64_C(14695981039346656037);
    for (unsigned i = 0; i < RASTER_SIDE * RASTER_SIDE; ++i) {
        hash = (hash ^ (pixels[i] & 255U)) * UINT64_C(1099511628211);
        hash = (hash ^ (pixels[i] >> 8)) * UINT64_C(1099511628211);
    }
    return hash;
}

int main(int argc, char **argv)
{
    if (argc != 3) return 2;
    const char *scenario = argv[1], *folder = argv[2];
    body_fixture_t *f = fixture_create();
    app_expression_player_handle_t player = app_expression_player_create(1000);
    uint16_t *pixels = calloc(RASTER_SIDE * RASTER_SIDE, sizeof(*pixels));
    char *path = malloc(strlen(folder) + 40);
    if (!player || !pixels || !path) return 3;
    uint32_t shown = 0;
    puts("ms,recipe,gesture,revision,body_state,target_valid,offset_deg,target_deg,correction,lease_us,face_frame,face_hash,event_result,flight_valid");
    for (unsigned t = 0; t <= 3400; t += 50) {
        const uint64_t now = 1000000U + (uint64_t)t * 1000U;
        app_response_event_kind_t event = t == 300 ?
            (strcmp(scenario, "wag") == 0 ? APP_RESPONSE_EVENT_TOUCH :
             APP_RESPONSE_EVENT_IDLE_LOOK) : APP_RESPONSE_EVENT_COUNT;
        if (t == 1100) {
            if (strcmp(scenario, "listen") == 0) f->context.voice = APP_RESPONSE_VOICE_LISTENING;
            if (strcmp(scenario, "cancel") == 0) event = APP_RESPONSE_EVENT_CANCEL;
            if (strcmp(scenario, "manual") == 0) f->context.user_control = true;
            if (strcmp(scenario, "estop") == 0) f->context.companion.estop_latched = true;
        }
        if (t == 1800) {
            f->context.voice = APP_RESPONSE_VOICE_NONE;
            f->context.user_control = false;
            f->context.companion.estop_latched = false;
        }
        const bool sample = strcmp(scenario, "stale") != 0 || t < 1100 || t >= 1600;
        fixture_resolve(f, now, event, sample);
        fixture_apply(f, now);
        if (shown != f->selected.revision) {
            assert(f->selected.listening ? app_expression_player_listen(player, (uint32_t)(now / 1000)) :
                app_expression_player_play(player, f->selected.emote, (uint32_t)(now / 1000)));
            shown = f->selected.revision;
        }
        (void)app_expression_player_tick(player, (uint32_t)(now / 1000));
        app_expression_player_snapshot_t face;
        assert(app_expression_player_read(player, &face) && !face.failed);
        assert(app_expression_player_draw(player, RASTER_SIDE, RASTER_SIDE,
            0, 0, RASTER_SIDE, RASTER_SIDE, pixels, RASTER_SIDE * 2U));
        const uint64_t hash = raster_hash(pixels);
        sprintf(path, "%s/%016" PRIx64 ".rgb565", folder, hash);
        FILE *file = fopen(path, "wb");
        assert(file && fwrite(pixels, sizeof(*pixels), RASTER_SIDE * RASTER_SIDE, file) ==
            RASTER_SIDE * RASTER_SIDE);
        assert(fclose(file) == 0);
        printf("%u,%s,%s,%" PRIu32 ",%s,%u,%.4f,%.4f,%.4f,%" PRIu64 ",%u,%016" PRIx64 ",%u,%u\n",
            t, app_response_recipe_name(f->selected.recipe),
            app_response_gesture_name(f->selected.gesture), f->selected.revision,
            app_body_response_state_name(f->output.state), (unsigned)f->output.target_valid,
            (double)f->output.offset_deg, (double)f->output.target.value,
            (double)f->preview.yaw_permille,
            f->output.target_valid ? f->output.target.expires_us - now : 0,
            face.frame, hash, (unsigned)f->selected.event_result, (unsigned)f->attitude.valid);
    }
    free(path); free(pixels);
    app_expression_player_destroy(player);
    fixture_destroy(f);
    return 0;
}
