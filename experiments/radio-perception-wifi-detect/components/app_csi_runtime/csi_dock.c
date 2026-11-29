// SPDX-License-Identifier: Apache-2.0
#include "app_csi_dock.h"
#include <limits.h>
#include <stddef.h>
#include <string.h>

app_csi_dock_config_t app_csi_dock_defaults(void)
{
    return (app_csi_dock_config_t){.still_ms=2000,.evidence_max_age_ms=250,
        .start_timeout_ms=3000,.capture_ms=15000,.cooldown_ms=5000,
        .data_max_age_ms=500};
}
bool app_csi_dock_init(app_csi_dock_t *s, const app_csi_dock_config_t *c)
{
    if (!s || !c || !c->still_ms || !c->evidence_max_age_ms ||
        !c->start_timeout_ms || !c->capture_ms || !c->cooldown_ms ||
        !c->data_max_age_ms) return false;
    memset(s,0,sizeof(*s)); s->config=*c; return true;
}
bool app_csi_dock_arm(app_csi_dock_t *s, uint64_t now, uint32_t budget)
{
    if (!s || !budget || budget>120000U || s->armed ||
        (s->phase!=APP_CSI_DOCK_OFF && s->phase!=APP_CSI_DOCK_EXPIRED) ||
        UINT64_MAX-now<budget || (s->have_clock && now<s->last_now)) return false;
    s->armed=true; s->deadline=now+budget; s->phase=APP_CSI_DOCK_OFF;
    s->reason=APP_CSI_DOCK_REASON_NONE; return true;
}
void app_csi_dock_disarm(app_csi_dock_t *s) {if(s) s->armed=false;}
static void transition(app_csi_dock_t *s, app_csi_dock_phase_t p,
    app_csi_dock_reason_t r, uint64_t now)
{
    s->phase=p; s->reason=r; s->phase_at=now;
}
static bool valid(const app_csi_dock_t *s, uint64_t now, const app_csi_dock_input_t *i)
{
    return i && i->indoor_dock && i->stationary && i->head_locked &&
        i->online && i->link_epoch && i->motion_epoch &&
        !i->propulsion_prepared && !i->interaction_busy &&
        i->evidence_ms<=now && now-i->evidence_ms<=s->config.evidence_max_age_ms;
}
static app_csi_dock_output_t output(const app_csi_dock_t *s, bool reset)
{
    return (app_csi_dock_output_t){.phase=s->phase,.reason=s->reason,
        .request_start=s->phase==APP_CSI_DOCK_STARTING,
        .request_stop=s->phase==APP_CSI_DOCK_STOPPING,.reset_baseline=reset,
        .observation_ready=s->phase==APP_CSI_DOCK_OBSERVING};
}
app_csi_dock_output_t app_csi_dock_step(app_csi_dock_t *s, uint64_t now,
    const app_csi_dock_input_t *i)
{
    if (!s) return (app_csi_dock_output_t){0};
    bool reset=false;
    if (!i || (s->have_clock && now<s->last_now)) {
        s->armed=false;
        transition(s,APP_CSI_DOCK_STOPPING,APP_CSI_DOCK_REASON_CONDITIONS,now);
        return output(s,true);
    }
    s->last_now=now; s->have_clock=true;
    const bool expired=s->armed && now>=s->deadline;
    if (expired) s->armed=false;
    if (!s->armed) {
        const app_csi_dock_reason_t reason=expired ? APP_CSI_DOCK_REASON_BUDGET :
            s->reason==APP_CSI_DOCK_REASON_BUDGET ? s->reason : APP_CSI_DOCK_REASON_DISARMED;
        if (i->capture_on || !i->owner_idle || s->phase==APP_CSI_DOCK_STARTING)
            transition(s,APP_CSI_DOCK_STOPPING,reason,now);
        else transition(s,reason==APP_CSI_DOCK_REASON_BUDGET ?
            APP_CSI_DOCK_EXPIRED : APP_CSI_DOCK_OFF,reason,now);
        return output(s,true);
    }
    const bool eligible=valid(s,now,i);
    const bool changed=s->link_epoch!=i->link_epoch || s->motion_epoch!=i->motion_epoch;
    if (!eligible || changed) {
        reset=true;
        const app_csi_dock_reason_t why=changed ?
            APP_CSI_DOCK_REASON_CHANGED : APP_CSI_DOCK_REASON_CONDITIONS;
        if (i->capture_on || !i->owner_idle || s->phase==APP_CSI_DOCK_STARTING ||
            s->phase==APP_CSI_DOCK_STOPPING) {
            const bool was_starting=s->phase==APP_CSI_DOCK_STARTING;
            transition(s,APP_CSI_DOCK_STOPPING,why,now);
            if (i->capture_on || !i->owner_idle || was_starting) return output(s,true);
        }
        s->link_epoch=i->link_epoch; s->motion_epoch=i->motion_epoch;
        transition(s,eligible ? APP_CSI_DOCK_SETTLING : APP_CSI_DOCK_OFF,why,now);
        return output(s,true);
    }
    switch (s->phase) {
    case APP_CSI_DOCK_OFF:
    case APP_CSI_DOCK_EXPIRED:
        if (i->capture_on || !i->owner_idle) transition(s,APP_CSI_DOCK_STOPPING,APP_CSI_DOCK_REASON_CHANGED,now);
        else transition(s,APP_CSI_DOCK_SETTLING,APP_CSI_DOCK_REASON_NONE,now);
        reset=true; break;
    case APP_CSI_DOCK_SETTLING:
        if (i->capture_on || !i->owner_idle) {
            transition(s,APP_CSI_DOCK_STOPPING,APP_CSI_DOCK_REASON_CHANGED,now);
            reset=true;
        } else if (now-s->phase_at>=s->config.still_ms) {
            s->previous_run=i->capture_run;
            transition(s,APP_CSI_DOCK_STARTING,APP_CSI_DOCK_REASON_NONE,now);
            reset=true;
        }
        break;
    case APP_CSI_DOCK_STARTING:
        if (now-s->phase_at>=s->config.start_timeout_ms) {
            transition(s,APP_CSI_DOCK_STOPPING,APP_CSI_DOCK_REASON_START_TIMEOUT,now);
            reset=true;
        } else if (i->capture_on && i->capture_run && i->capture_run!=s->previous_run) {
            s->active_run=i->capture_run; s->capture_at=now;
            transition(s,APP_CSI_DOCK_BASELINE,APP_CSI_DOCK_REASON_NONE,now);
        }
        break;
    case APP_CSI_DOCK_BASELINE:
    case APP_CSI_DOCK_OBSERVING:
        if (!i->capture_on || i->capture_run!=s->active_run) {
            transition(s,APP_CSI_DOCK_STOPPING,APP_CSI_DOCK_REASON_CHANGED,now); reset=true;
        } else if (now-s->capture_at>=s->config.capture_ms) {
            transition(s,APP_CSI_DOCK_STOPPING,APP_CSI_DOCK_REASON_WINDOW,now); reset=true;
        } else {
            const bool fresh=i->last_frame_ms>=s->capture_at && i->last_frame_ms<=now &&
                now-i->last_frame_ms<=s->config.data_max_age_ms;
            if (s->phase==APP_CSI_DOCK_OBSERVING && (!fresh || !i->baseline_ready)) {
                transition(s,APP_CSI_DOCK_STOPPING,APP_CSI_DOCK_REASON_DATA_GAP,now); reset=true;
            } else if (fresh && i->baseline_ready)
                transition(s,APP_CSI_DOCK_OBSERVING,APP_CSI_DOCK_REASON_NONE,now);
        }
        break;
    case APP_CSI_DOCK_STOPPING:
        if (!i->capture_on && i->owner_idle) {
            transition(s,APP_CSI_DOCK_COOLDOWN,s->reason,now); reset=true;
        }
        break;
    case APP_CSI_DOCK_COOLDOWN:
        if (i->capture_on || !i->owner_idle) transition(s,APP_CSI_DOCK_STOPPING,APP_CSI_DOCK_REASON_CHANGED,now);
        else if (now-s->phase_at>=s->config.cooldown_ms) {
            transition(s,APP_CSI_DOCK_SETTLING,APP_CSI_DOCK_REASON_NONE,now); reset=true;
        }
        break;
    }
    return output(s,reset);
}
