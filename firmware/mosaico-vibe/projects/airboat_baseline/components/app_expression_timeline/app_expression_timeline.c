// SPDX-License-Identifier: Apache-2.0

#include "app_expression_timeline.h"

#include <stddef.h>
#include <string.h>

typedef struct {
    uint32_t at_ms;
    app_companion_expression_t expression;
    int16_t motion_axis[APP_EXPRESSION_AXIS_COUNT];
    app_expression_face_t face;
} keyframe_t;

typedef struct {
    const keyframe_t *frames;
    size_t frame_count;
} clip_definition_t;

static const keyframe_t wake_frames[] = {
    {0U, APP_COMPANION_EXPRESSION_SLEEPING, {0, 0, 0}, {0, 0, 70, 0}},
    {220U, APP_COMPANION_EXPRESSION_WAKING, {0, 0, 0}, {0, 0, 400, 100}},
    {650U, APP_COMPANION_EXPRESSION_CURIOUS, {0, 0, 0}, {0, 0, 1000, 200}},
    {1200U, APP_COMPANION_EXPRESSION_CURIOUS, {0, 0, 0}, {0, 0, 900, 100}},
};

static const keyframe_t look_around_frames[] = {
    {0U, APP_COMPANION_EXPRESSION_CURIOUS, {0, 0, 0}, {0, 0, 900, 100}},
    {300U, APP_COMPANION_EXPRESSION_CURIOUS, {0, 0, 0}, {700, 0, 1000, 100}},
    {650U, APP_COMPANION_EXPRESSION_CURIOUS, {0, 220, 0}, {700, 0, 1000, 100}},
    {900U, APP_COMPANION_EXPRESSION_CURIOUS, {0, 220, 0}, {-700, 0, 1000, 100}},
    {1100U, APP_COMPANION_EXPRESSION_CURIOUS, {0, -220, 0}, {-700, 0, 1000, 100}},
    {1550U, APP_COMPANION_EXPRESSION_CURIOUS, {0, 160, 0}, {0, 0, 900, 200}},
    {1950U, APP_COMPANION_EXPRESSION_CURIOUS, {0, 0, 0}, {0, 0, 80, 200}},
    {2300U, APP_COMPANION_EXPRESSION_CURIOUS, {0, 0, 0}, {0, 0, 900, 100}},
};

static const keyframe_t tail_wag_frames[] = {
    {0U, APP_COMPANION_EXPRESSION_CURIOUS, {0, 0, 0}, {0, 0, 700, 650}},
    {250U, APP_COMPANION_EXPRESSION_CURIOUS, {0, 150, 0}, {100, 0, 700, 650}},
    {600U, APP_COMPANION_EXPRESSION_CURIOUS, {0, -130, 0}, {-100, 0, 700, 650}},
    {950U, APP_COMPANION_EXPRESSION_CURIOUS, {0, 90, 0}, {70, 0, 700, 500}},
    {1300U, APP_COMPANION_EXPRESSION_CURIOUS, {0, -70, 0}, {-40, 0, 800, 350}},
    {1700U, APP_COMPANION_EXPRESSION_CURIOUS, {0, 0, 0}, {0, 0, 900, 100}},
};

static const keyframe_t spin_preview_frames[] = {
    {0U, APP_COMPANION_EXPRESSION_CURIOUS, {0, 0, 0}, {0, 0, 700, 700}},
    {300U, APP_COMPANION_EXPRESSION_CURIOUS, {0, 120, 0}, {400, 0, 700, 700}},
    {600U, APP_COMPANION_EXPRESSION_CURIOUS, {0, 300, 0}, {400, 0, 650, 700}},
    {2300U, APP_COMPANION_EXPRESSION_CURIOUS, {0, 180, 0}, {0, 0, 700, 500}},
    {3000U, APP_COMPANION_EXPRESSION_CURIOUS, {0, 0, 0}, {0, 0, 900, 100}},
};

static const keyframe_t quiet_frames[] = {
    {0U, APP_COMPANION_EXPRESSION_DOCKED, {0, 0, 0}, {0, 0, 650, 100}},
    {2000U, APP_COMPANION_EXPRESSION_DOCKED, {0, 0, 0}, {0, 0, 750, 100}},
    {2400U, APP_COMPANION_EXPRESSION_DOCKED, {0, 0, 0}, {0, 0, 80, 100}},
    {2550U, APP_COMPANION_EXPRESSION_DOCKED, {0, 0, 0}, {0, 0, 700, 100}},
    {6000U, APP_COMPANION_EXPRESSION_DOCKED, {0, 0, 0}, {0, 0, 650, 100}},
};

/* Large-balloon play: longer drive lobes, then at least 1200 ms at zero before
 * reversal. Zero vectors are coast frames in both consumers, including yaw.
 * Legacy reply/tilt clips above keep their original timing. */
static const keyframe_t idle_look_frames[] = {
    {0U, APP_COMPANION_EXPRESSION_CURIOUS, {0, 0, 0}, {0, 0, 900, 100}},
    {600U, APP_COMPANION_EXPRESSION_CURIOUS, {300, 0, 300}, {700, 0, 1000, 100}},
    {1300U, APP_COMPANION_EXPRESSION_CURIOUS, {350, 500, 350}, {700, 0, 1000, 100}},
    {1800U, APP_COMPANION_EXPRESSION_CURIOUS, {0, 500, 0}, {700, 0, 1000, 100}},
    {2600U, APP_COMPANION_EXPRESSION_CURIOUS, {0, 500, 0}, {-700, 0, 1000, 100}},
    {3200U, APP_COMPANION_EXPRESSION_CURIOUS, {0, 0, 0}, {-700, 0, 1000, 100}},
    {4400U, APP_COMPANION_EXPRESSION_CURIOUS, {0, 0, 0}, {-700, 0, 1000, 100}},
    {4800U, APP_COMPANION_EXPRESSION_CURIOUS, {-300, -500, -300}, {-700, 0, 1000, 100}},
    {5700U, APP_COMPANION_EXPRESSION_CURIOUS, {0, -500, 0}, {-700, 0, 1000, 100}},
    {6500U, APP_COMPANION_EXPRESSION_CURIOUS, {0, -500, 0}, {0, 0, 900, 200}},
    {7100U, APP_COMPANION_EXPRESSION_CURIOUS, {0, 0, 0}, {0, 0, 80, 200}},
    {8300U, APP_COMPANION_EXPRESSION_CURIOUS, {0, 0, 0}, {0, 0, 900, 100}},
};

static const keyframe_t idle_sway_frames[] = {
    {0U, APP_COMPANION_EXPRESSION_CURIOUS, {0, 0, 0}, {0, 0, 700, 650}},
    {500U, APP_COMPANION_EXPRESSION_CURIOUS, {350, 350, 350}, {100, 0, 700, 650}},
    {1200U, APP_COMPANION_EXPRESSION_CURIOUS, {350, 350, 350}, {100, 0, 700, 650}},
    {1500U, APP_COMPANION_EXPRESSION_CURIOUS, {0, 0, 0}, {-100, 0, 700, 650}},
    {2700U, APP_COMPANION_EXPRESSION_CURIOUS, {0, 0, 0}, {-100, 0, 700, 650}},
    {3200U, APP_COMPANION_EXPRESSION_CURIOUS, {-350, -350, -350}, {-100, 0, 700, 650}},
    {3900U, APP_COMPANION_EXPRESSION_CURIOUS, {-350, -350, -350}, {-100, 0, 700, 650}},
    {4200U, APP_COMPANION_EXPRESSION_CURIOUS, {0, 0, 0}, {70, 0, 700, 500}},
    {5400U, APP_COMPANION_EXPRESSION_CURIOUS, {0, 0, 0}, {70, 0, 700, 500}},
    {5900U, APP_COMPANION_EXPRESSION_CURIOUS, {300, 250, 300}, {70, 0, 700, 500}},
    {6600U, APP_COMPANION_EXPRESSION_CURIOUS, {300, 250, 300}, {70, 0, 700, 500}},
    {6900U, APP_COMPANION_EXPRESSION_CURIOUS, {0, 0, 0}, {-40, 0, 800, 350}},
    {8100U, APP_COMPANION_EXPRESSION_CURIOUS, {0, 0, 0}, {-40, 0, 800, 350}},
    {8600U, APP_COMPANION_EXPRESSION_CURIOUS, {-300, -250, -300}, {-40, 0, 800, 350}},
    {9300U, APP_COMPANION_EXPRESSION_CURIOUS, {-300, -250, -300}, {-40, 0, 800, 350}},
    {9600U, APP_COMPANION_EXPRESSION_CURIOUS, {0, 0, 0}, {0, 0, 900, 100}},
    {10800U, APP_COMPANION_EXPRESSION_CURIOUS, {0, 0, 0}, {0, 0, 900, 100}},
};

static const keyframe_t soft_settle_frames[] = {
    {0U, APP_COMPANION_EXPRESSION_SLEEPING, {0, 0, 0}, {0, 0, 700, 100}},
    {700U, APP_COMPANION_EXPRESSION_SLEEPING, {-180, 0, 0}, {0, 0, 650, 100}},
    {1100U, APP_COMPANION_EXPRESSION_SLEEPING, {0, 0, 0}, {0, 0, 650, 100}},
    {3600U, APP_COMPANION_EXPRESSION_SLEEPING, {0, 0, 0}, {0, 0, 550, 100}},
    {4300U, APP_COMPANION_EXPRESSION_SLEEPING, {120, 0, 0}, {0, 0, 650, 100}},
    {4700U, APP_COMPANION_EXPRESSION_SLEEPING, {0, 0, 0}, {0, 0, 650, 100}},
    {8500U, APP_COMPANION_EXPRESSION_SLEEPING, {0, 0, 0}, {0, 0, 700, 100}},
};

static const clip_definition_t clip_definitions[] = {
    [APP_EXPRESSION_CLIP_WAKE] = {
        wake_frames, sizeof(wake_frames) / sizeof(wake_frames[0])
    },
    [APP_EXPRESSION_CLIP_LOOK_AROUND] = {
        look_around_frames, sizeof(look_around_frames) / sizeof(look_around_frames[0])
    },
    [APP_EXPRESSION_CLIP_TAIL_WAG] = {
        tail_wag_frames, sizeof(tail_wag_frames) / sizeof(tail_wag_frames[0])
    },
    [APP_EXPRESSION_CLIP_SPIN_PREVIEW] = {
        spin_preview_frames, sizeof(spin_preview_frames) / sizeof(spin_preview_frames[0])
    },
    [APP_EXPRESSION_CLIP_QUIET] = {
        quiet_frames, sizeof(quiet_frames) / sizeof(quiet_frames[0])
    },
    [APP_EXPRESSION_CLIP_IDLE_LOOK] = {
        idle_look_frames, sizeof(idle_look_frames) / sizeof(idle_look_frames[0])
    },
    [APP_EXPRESSION_CLIP_IDLE_SWAY] = {
        idle_sway_frames, sizeof(idle_sway_frames) / sizeof(idle_sway_frames[0])
    },
    [APP_EXPRESSION_CLIP_SOFT_SETTLE] = {
        soft_settle_frames, sizeof(soft_settle_frames) / sizeof(soft_settle_frames[0])
    },
};

static bool valid_clip(app_expression_clip_t clip)
{
    return clip >= APP_EXPRESSION_CLIP_WAKE &&
           clip <= APP_EXPRESSION_CLIP_SOFT_SETTLE;
}

static const clip_definition_t *definition_for(app_expression_clip_t clip)
{
    return valid_clip(clip) ? &clip_definitions[clip] : NULL;
}

static uint32_t duration_for(const clip_definition_t *definition)
{
    return definition->frames[definition->frame_count - 1U].at_ms;
}

uint32_t app_expression_timeline_duration_ms(app_expression_clip_t clip)
{
    const clip_definition_t *definition = definition_for(clip);
    return definition ? duration_for(definition) : 0U;
}

static int16_t interpolate(int16_t first, int16_t second, uint32_t numerator,
                           uint32_t denominator)
{
    const int32_t delta = (int32_t)second - (int32_t)first;
    return (int16_t)((int32_t)first + (delta * (int32_t)numerator) /
                     (int32_t)denominator);
}

static void write_frame(const keyframe_t *frame,
                        app_expression_timeline_snapshot_t *snapshot)
{
    snapshot->expression = frame->expression;
    snapshot->face = frame->face;
    memcpy(snapshot->motion_axis, frame->motion_axis,
           sizeof(snapshot->motion_axis));
}

app_expression_timeline_result_t app_expression_timeline_init(
    app_expression_timeline_t *timeline)
{
    if (!timeline) {
        return APP_EXPRESSION_TIMELINE_INVALID_ARGUMENT;
    }
    memset(timeline, 0, sizeof(*timeline));
    timeline->clip = APP_EXPRESSION_CLIP_WAKE;
    return APP_EXPRESSION_TIMELINE_OK;
}

app_expression_timeline_result_t app_expression_timeline_start(
    app_expression_timeline_t *timeline, app_expression_clip_t clip,
    uint32_t now_ms, uint32_t owner_epoch)
{
    if (!timeline) {
        return APP_EXPRESSION_TIMELINE_INVALID_ARGUMENT;
    }
    if (!valid_clip(clip)) {
        return APP_EXPRESSION_TIMELINE_INVALID_CLIP;
    }
    timeline->clip = clip;
    timeline->started_at_ms = now_ms;
    timeline->owner_epoch = owner_epoch;
    ++timeline->revision;
    timeline->running = true;
    return APP_EXPRESSION_TIMELINE_OK;
}

app_expression_timeline_result_t app_expression_timeline_cancel(
    app_expression_timeline_t *timeline)
{
    if (!timeline) {
        return APP_EXPRESSION_TIMELINE_INVALID_ARGUMENT;
    }
    ++timeline->revision;
    timeline->running = false;
    return APP_EXPRESSION_TIMELINE_OK;
}

app_expression_timeline_result_t app_expression_timeline_sample(
    const app_expression_timeline_t *timeline, uint32_t now_ms,
    uint32_t owner_epoch, app_expression_timeline_snapshot_t *out_snapshot)
{
    if (!timeline || !out_snapshot) {
        return APP_EXPRESSION_TIMELINE_INVALID_ARGUMENT;
    }
    memset(out_snapshot, 0, sizeof(*out_snapshot));
    out_snapshot->clip = timeline->clip;
    out_snapshot->revision = timeline->revision;
    out_snapshot->sampled_at_ms = now_ms;
    out_snapshot->action_epoch = timeline->owner_epoch;
    out_snapshot->expression = APP_COMPANION_EXPRESSION_SLEEPING;
    if (!valid_clip(timeline->clip)) {
        return APP_EXPRESSION_TIMELINE_INVALID_CLIP;
    }
    if (!timeline->running) {
        out_snapshot->finished = true;
        return APP_EXPRESSION_TIMELINE_OK;
    }
    if (owner_epoch != timeline->owner_epoch) {
        out_snapshot->finished = true;
        out_snapshot->cancelled = true;
        return APP_EXPRESSION_TIMELINE_OK;
    }

    const clip_definition_t *definition = definition_for(timeline->clip);
    const uint32_t elapsed = now_ms - timeline->started_at_ms;
    const uint32_t duration = duration_for(definition);
    out_snapshot->elapsed_ms = elapsed;
    if (elapsed >= duration) {
        write_frame(&definition->frames[definition->frame_count - 1U], out_snapshot);
        out_snapshot->finished = true;
        out_snapshot->progress_permille = 1000U;
        return APP_EXPRESSION_TIMELINE_OK;
    }

    out_snapshot->running = true;
    const uint32_t remaining = duration - elapsed;
    out_snapshot->valid_for_ms = (uint16_t)(remaining < APP_EXPRESSION_INTENT_TTL_MS
                                          ? remaining : APP_EXPRESSION_INTENT_TTL_MS);
    out_snapshot->progress_permille = (uint16_t)((elapsed * 1000U) / duration);
    size_t index = 0U;
    while (index + 1U < definition->frame_count &&
           elapsed >= definition->frames[index + 1U].at_ms) {
        ++index;
    }
    const keyframe_t *first = &definition->frames[index];
    if (index + 1U == definition->frame_count) {
        write_frame(first, out_snapshot);
        return APP_EXPRESSION_TIMELINE_OK;
    }
    const keyframe_t *second = &definition->frames[index + 1U];
    const uint32_t segment_elapsed = elapsed - first->at_ms;
    const uint32_t segment_duration = second->at_ms - first->at_ms;
    write_frame(first, out_snapshot);
    out_snapshot->face.gaze_x_permille = interpolate(
        first->face.gaze_x_permille, second->face.gaze_x_permille,
        segment_elapsed, segment_duration);
    out_snapshot->face.gaze_y_permille = interpolate(
        first->face.gaze_y_permille, second->face.gaze_y_permille,
        segment_elapsed, segment_duration);
    out_snapshot->face.eye_open_permille = (uint16_t)interpolate(
        (int16_t)first->face.eye_open_permille, (int16_t)second->face.eye_open_permille,
        segment_elapsed, segment_duration);
    out_snapshot->face.smile_permille = (uint16_t)interpolate(
        (int16_t)first->face.smile_permille, (int16_t)second->face.smile_permille,
        segment_elapsed, segment_duration);
    for (size_t axis = 0U; axis < APP_EXPRESSION_AXIS_COUNT; ++axis) {
        out_snapshot->motion_axis[axis] = interpolate(
            first->motion_axis[axis], second->motion_axis[axis],
            segment_elapsed, segment_duration);
    }
    return APP_EXPRESSION_TIMELINE_OK;
}

bool app_expression_timeline_read_motion(
    const app_expression_timeline_t *timeline,
    const app_expression_timeline_snapshot_t *snapshot,
    const app_companion_state_snapshot_t *state, uint32_t now_ms,
    app_expression_motion_intent_t *out_intent)
{
    if (!out_intent) {
        return false;
    }
    memset(out_intent, 0, sizeof(*out_intent));
    if (!timeline || !snapshot || !state || !timeline->running ||
        timeline->revision != snapshot->revision || timeline->clip != snapshot->clip ||
        timeline->owner_epoch != snapshot->action_epoch ||
        !valid_clip(snapshot->clip) ||
        !snapshot->running || snapshot->finished ||
        snapshot->cancelled || snapshot->clip == APP_EXPRESSION_CLIP_SPIN_PREVIEW ||
        snapshot->action_epoch != state->action_epoch ||
        snapshot->valid_for_ms == 0U ||
        snapshot->valid_for_ms > APP_EXPRESSION_INTENT_TTL_MS ||
        now_ms - snapshot->sampled_at_ms >= snapshot->valid_for_ms ||
        state->mode != APP_COMPANION_MODE_TETHERED || !state->motion_allowed ||
        state->safety_blocked || state->estop_latched || state->sensor_stale) {
        return false;
    }
    for (size_t axis = 0U; axis < APP_EXPRESSION_AXIS_COUNT; ++axis) {
        if (snapshot->motion_axis[axis] < -1000 || snapshot->motion_axis[axis] > 1000) {
            return false;
        }
    }
    memcpy(out_intent->axis, snapshot->motion_axis, sizeof(out_intent->axis));
    return true;
}
