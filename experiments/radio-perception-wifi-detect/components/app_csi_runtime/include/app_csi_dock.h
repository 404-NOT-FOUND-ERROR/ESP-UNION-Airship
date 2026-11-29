// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    APP_CSI_DOCK_OFF, APP_CSI_DOCK_SETTLING, APP_CSI_DOCK_STARTING,
    APP_CSI_DOCK_BASELINE, APP_CSI_DOCK_OBSERVING, APP_CSI_DOCK_STOPPING,
    APP_CSI_DOCK_COOLDOWN, APP_CSI_DOCK_EXPIRED
} app_csi_dock_phase_t;
typedef enum {
    APP_CSI_DOCK_REASON_NONE, APP_CSI_DOCK_REASON_DISARMED,
    APP_CSI_DOCK_REASON_CONDITIONS, APP_CSI_DOCK_REASON_CHANGED,
    APP_CSI_DOCK_REASON_START_TIMEOUT, APP_CSI_DOCK_REASON_DATA_GAP,
    APP_CSI_DOCK_REASON_WINDOW, APP_CSI_DOCK_REASON_BUDGET
} app_csi_dock_reason_t;
typedef struct {
    uint32_t still_ms, evidence_max_age_ms, start_timeout_ms;
    uint32_t capture_ms, cooldown_ms, data_max_age_ms;
} app_csi_dock_config_t;
typedef struct {
    uint64_t evidence_ms, last_frame_ms;
    uint32_t link_epoch, motion_epoch, capture_run;
    bool indoor_dock, stationary, head_locked, online;
    bool propulsion_prepared, interaction_busy, capture_on, owner_idle;
    bool baseline_ready; /* Only a validated detector may assert this. */
} app_csi_dock_input_t;
typedef struct {
    app_csi_dock_phase_t phase;
    app_csi_dock_reason_t reason;
    bool request_start, request_stop, reset_baseline, observation_ready;
} app_csi_dock_output_t;
/* Single owner, monotonic milliseconds, no tasks, SDK, heap or hardware access.
 * Fields are state storage; mutate state through these APIs only. */
typedef struct {
    app_csi_dock_config_t config;
    uint64_t deadline, phase_at, capture_at, last_now;
    uint32_t link_epoch, motion_epoch, previous_run, active_run;
    app_csi_dock_phase_t phase;
    app_csi_dock_reason_t reason;
    bool armed, have_clock;
} app_csi_dock_t;
/* Timings are integration candidates, not measured sensing performance. */
app_csi_dock_config_t app_csi_dock_defaults(void);
bool app_csi_dock_init(app_csi_dock_t *s, const app_csi_dock_config_t *config);
/* Bounded attention session, up to 120 seconds. Running sessions cannot extend.
 * Step to OFF/EXPIRED after disarm before arming again. */
bool app_csi_dock_arm(app_csi_dock_t *s, uint64_t now_ms, uint32_t budget_ms);
void app_csi_dock_disarm(app_csi_dock_t *s);
/* Start/stop are level requests. After processing STOP the owner acknowledges
 * with owner_idle=true and capture_on=false; pending starts must be canceled.
 * idle also requires any experiment export to be saved or explicitly released.
 * Start requires a new nonzero capture_run. */
app_csi_dock_output_t app_csi_dock_step(app_csi_dock_t *s, uint64_t now_ms,
    const app_csi_dock_input_t *input);
