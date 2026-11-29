// SPDX-License-Identifier: Apache-2.0
#include "ui_body_control.h"
#include "app_airboat_clock.h"
#include "bundle_gsp.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#define BODY_PREPARE_CONFIRM_MS 700U

static bool profile_equal(const app_motion_profile_t *a, const app_motion_profile_t *b)
{
    uint8_t left[APP_MOTION_PROFILE_BYTES],right[APP_MOTION_PROFILE_BYTES];
    return app_motion_profile_encode(a,left) && app_motion_profile_encode(b,right) &&
        memcmp(left,right,sizeof(left))==0;
}

void ui_body_control_init(ui_body_control_t *v, esp_gsp_handle_t ui,
    app_motor_control_handle_t motor, app_settings_handle_t settings, app_peripherals_handle_t peripherals)
{
    memset(v,0,sizeof(*v)); v->ui=ui; v->motor=motor; v->settings=settings; v->peripherals=peripherals;
    app_body_response_default_config(&v->config);
    v->config.limit_permille=APP_MOTOR_CONTROL_MANUAL_MAX;
    (void)app_body_response_init(&v->adapter,&v->config);
    app_motion_profile_default(&v->draft);
    if (settings && app_settings_read_motion(settings,&v->saved)==APP_SETTINGS_OK) {
        v->draft=v->saved.profile;
        (void)app_motor_motion_configure(motor,&v->saved.profile);
    }
}

void ui_body_control_stop(ui_body_control_t *v)
{
    app_body_choreography_cancel(&v->choreography);
    v->choreography_page=false;
    v->clip_active=v->music_active=false;
    (void)app_motor_motion_stop(v->motor,v->snapshot.epoch);
    app_body_response_cancel(&v->adapter);

}

void ui_body_control_cancel_episode(ui_body_control_t *v)
{
    if(v->choreography.view.active)v->completed_body_revision=v->choreography_revision;
    app_body_choreography_cancel(&v->choreography);
    v->choreography_page=false;
    v->clip_active=v->music_active=false;
    app_body_response_cancel(&v->adapter);

    ++v->generation;
}

bool ui_body_control_can_enable(ui_body_control_t *v)
{
    if (!v) return false;
    (void)app_motor_control_read(v->motor,&v->safety);
    return v->saved.saved && app_motion_profile_ready(&v->saved.profile) &&
        v->snapshot.attitude.valid && v->snapshot.attitude.heading_valid &&
        v->snapshot.attitude.age_us<100000U && fabsf(v->snapshot.attitude.roll_deg)<=60 &&
        fabsf(v->snapshot.attitude.pitch_deg)<=60 && !v->safety.emergency_stop_latched &&
        !v->snapshot.environment.head_blocked &&
        (!v->snapshot.environment.altitude_sensor_ready || v->snapshot.environment.altitude_valid);
}

bool ui_body_control_needs_installation(const ui_body_control_t *v)
{
    return !v || !v->saved.saved || !app_motion_profile_ready(&v->saved.profile);
}

bool ui_body_control_actions_active(const ui_body_control_t *v)
{
    return v && v->session==UI_BODY_ON && v->snapshot.prepared;
}

bool ui_body_control_performing(const ui_body_control_t *v)
{return v && (v->choreography.view.active || v->clip_active || v->music_active);}

bool ui_body_control_actions_enabled(const ui_body_control_t *v)
{ return v && (v->session==UI_BODY_STARTING || v->session==UI_BODY_ON ||
    v->session==UI_BODY_SUSPENDED); }

bool ui_body_control_set_actions(ui_body_control_t *v, bool enabled, bool prepare)
{
    if (!v) return false;
    (void)app_motor_control_read(v->motor,&v->safety);
    if (!enabled) {
        ui_body_control_cancel_episode(v);
        v->session=UI_BODY_OFF;

        app_body_response_cancel(&v->adapter);
        v->adapter.have_scope=false;
        ++v->generation;
        (void)app_motor_motion_stop(v->motor,v->snapshot.epoch);
        (void)app_motor_motion_read(v->motor,&v->snapshot);
        return true;
    }
    if (v->session==UI_BODY_STARTING || ui_body_control_actions_active(v)) return true;
    if (!ui_body_control_can_enable(v)) return false;
    if (!profile_equal(&v->saved.profile,&v->snapshot.profile)) return false;
    if (prepare && !v->snapshot.prepared &&
        app_motor_motion_prepare(v->motor,v->snapshot.epoch)!=APP_MOTOR_CONTROL_OK) return false;
    if (!ui_body_control_actions_enabled(v)) {
        app_body_response_cancel(&v->adapter);
        v->adapter.have_scope=false;
        ++v->generation;
    }
    v->session=prepare && !v->snapshot.prepared ? UI_BODY_STARTING : UI_BODY_ON;
    if (v->session==UI_BODY_STARTING) v->enable_started_ms=app_airboat_clock_now_ms();
    return true;
}

const char *ui_body_control_music_emote(uint8_t id, uint32_t progress_ms)
{
    if (id==1U) return progress_ms%8500U<3200U ? "funny" : "winking";
    if (id==2U) {
        const uint32_t phase=progress_ms%10000U;
        return phase<3300U ? "confident" : phase<6800U ? "happy" : "beat_swing";
    }
    if (id==3U) return progress_ms%12000U<4000U ? "confident" : "look_left";
    return "relaxed";
}

void ui_body_control_poll(ui_body_control_t *v, app_companion_state_t *companion, uint32_t now_ms)
{
    (void)app_motor_motion_read(v->motor,&v->snapshot);
    if (v->settings) (void)app_settings_read_motion(v->settings,&v->saved);
    const bool prepared=v->snapshot.prepared;
    if (v->session==UI_BODY_STARTING) {
        if (prepared) v->session=UI_BODY_ON;
        else if ((uint32_t)(now_ms-v->enable_started_ms)>=BODY_PREPARE_CONFIRM_MS) {
            v->session=UI_BODY_FAILED;
            (void)app_motor_motion_stop(v->motor,v->snapshot.epoch);
        }
    }
    if (!prepared && v->session==UI_BODY_ON) v->session=UI_BODY_FAILED;
    if(!prepared && v->choreography.view.active)ui_body_control_cancel_episode(v);
    if (prepared != v->was_prepared) {
        app_companion_transition_t transition;
        (void)app_companion_state_dispatch(companion,prepared ? APP_COMPANION_EVENT_ENTER_TETHERED :
            APP_COMPANION_EVENT_EXIT_TO_BERTH,now_ms,&transition);
        app_body_response_cancel(&v->adapter);
        v->was_prepared=prepared;

    }
}

static float wrap(float value)
{
    if (value>180) value-=360;
    if (value< -180) value+=360;
    return value;
}

static app_body_act_input_t choreography_input(ui_body_control_t *v,bool allowed)
{
    return (app_body_act_input_t){.attitude=&v->snapshot.attitude,.allowed=allowed,
        .height_valid=v->snapshot.environment.altitude_valid,
        .height_sample_us=v->snapshot.environment.sampled_us,
        .height_cm=v->snapshot.environment.altitude_cm,
        .vertical_speed_cm_s=v->snapshot.environment.vertical_speed_cm_s};
}

static app_body_act_t response_action(const app_response_snapshot_t *r)
{
    if(!strcmp(r->emote,"angry"))return APP_BODY_ACT_PEEK;
    if(!strcmp(r->emote,"surprised"))return APP_BODY_ACT_BUBBLE;
    return r->gesture==APP_RESPONSE_GESTURE_LOOK?APP_BODY_ACT_LOOK:APP_BODY_ACT_SWAY;
}

static void submit_choreography(ui_body_control_t *v,uint64_t now_us)
{
    const app_body_act_output_t *a=&v->choreography.view;
    v->command.request=(app_motion_request_t){.generation=v->generation,.active=true,
        .target={.mode=APP_FLIGHT_EXPRESSIVE_HEADING,.epoch=v->snapshot.attitude.epoch,
            .sequence=++v->sequence,.issued_us=now_us,
            .expires_us=now_us+APP_EXPRESSION_INTENT_TTL_MS*1000U,
            .value=a->yaw_deg,.limit_permille=a->yaw_enabled?APP_MOTOR_CONTROL_MANUAL_MAX:0},
        .height_target_valid=a->active && a->height_enabled,.height_target_cm=a->height_cm};
}

void ui_body_control_submit(ui_body_control_t *v, const app_response_t *owner,
    const app_response_snapshot_t *response, const app_companion_state_snapshot_t *companion,
    const app_audio_snapshot_t *music, bool home, bool action_page, uint64_t now_us)
{
    if (v->session==UI_BODY_SUSPENDED && (home || action_page) && !v->snapshot.prepared) {
        if (!ui_body_control_set_actions(v,true,true)) v->session=UI_BODY_FAILED;
    }
    const bool new_response=v->response_revision!=response->revision;
    if(new_response)v->response_revision=response->revision;
    const bool song=home && music && music->local_music && music->state==APP_AUDIO_PLAYING;
    const bool new_song=song && (!v->music_seen || v->music_id!=music->music_id);
    v->music_seen=song;
    if(!song)v->music_active=false;
    /* Record every candidate even while unprepared/busy. Neither a completed
     * expression nor a new song may leave a deferred body action behind. */
    if (!v->snapshot.prepared) return;
    const bool permission=ui_body_control_actions_active(v) && (home || action_page) &&
        !companion->safety_blocked && !companion->estop_latched && !companion->sensor_stale &&
        !v->snapshot.environment.head_blocked;
    if(!permission && ui_body_control_performing(v))ui_body_control_cancel_episode(v);
    const bool was_busy=ui_body_control_performing(v);
    v->command=(app_motor_motion_command_t){.epoch=v->snapshot.epoch,.issued_us=now_us,
        .pause=!permission || (!home && !v->choreography_page)};
    const bool candidate=home && permission && response->body_enabled &&
        response->gesture!=APP_RESPONSE_GESTURE_NONE &&
        (response->recipe==APP_RESPONSE_IDLE_LOOK || response->recipe==APP_RESPONSE_REPLY ||
         response->recipe==APP_RESPONSE_ACKNOWLEDGE || response->recipe==APP_RESPONSE_ATTEND);
    if(new_response && !was_busy && candidate && v->completed_body_revision!=response->revision) {
        ++v->generation;
        v->choreography_revision=response->revision;
        v->choreography_owned=false;
        if(response->recipe==APP_RESPONSE_IDLE_LOOK) {
            const app_body_act_input_t in=choreography_input(v,true);
            (void)app_body_choreography_start(&v->choreography,response_action(response),
                strcmp(response->emote,"look_right")==0,&in,now_us);
            if(!v->choreography.view.active)v->completed_body_revision=response->revision;
        } else {
            /* Freeze only the accepted body score. Display/dialogue retain their
             * live response owner, so later emotions never change this score. */
            v->motion_response_owner=*owner;v->motion_response=*response;
            v->motion_companion=*companion;v->clip_active=true;
        }
    }
    if(new_song) {
        if(!was_busy && !v->choreography.view.active && !v->clip_active && permission) {
            ++v->generation;v->music_anchor=v->snapshot.attitude.yaw_deg;
            v->music_active=true;
        }
        v->music_id=music->music_id;
    }
    if(v->choreography.view.active) {
        const app_motion_snapshot_t *a=&v->snapshot.arbitration;
        if(a->target_valid && a->generation==v->generation)v->choreography_owned=true;
        const bool allowed=permission && (v->choreography_page?action_page:home) &&
            (!v->choreography_owned || (a->target_valid && a->generation==v->generation));
        const app_body_act_input_t in=choreography_input(v,allowed);
        app_body_choreography_tick(&v->choreography,&in,now_us);
        if(!v->choreography.view.active) {
            if(!v->choreography_page)v->completed_body_revision=v->choreography_revision;
            v->choreography_page=false;++v->generation;
        }
        v->command.pause=false;submit_choreography(v,now_us);
    } else if(v->clip_active) {
        v->motion_companion=*companion;
        (void)app_expression_timeline_sample(&v->motion_response_owner.timeline,
            (uint32_t)(now_us/1000U),v->motion_response.action_epoch,&v->motion_response.expression);
        (void)app_body_response_update(&v->adapter,&v->motion_response_owner,&v->motion_response,
            &v->motion_companion,&v->snapshot.attitude,now_us,&v->candidate);
        if(!v->candidate.target_valid) {
            v->clip_active=false;v->completed_body_revision=v->motion_response.revision;++v->generation;
        }
        v->command.pause=false;
        v->command.request=(app_motion_request_t){.generation=v->generation,.active=v->candidate.target_valid,
            .target=v->candidate.target,.lift_permille=v->candidate.lift_permille,
            .thrust_permille=v->candidate.thrust_permille};
    } else if(v->music_active && song) {
        int16_t axis[3]={0};(void)app_body_song_sample(music->music_id,music->progress_ms,axis);
        v->command.pause=false;
        v->command.request=(app_motion_request_t){.generation=v->generation,.active=true,
            .target={.mode=APP_FLIGHT_HEADING,.epoch=v->snapshot.attitude.epoch,
                .sequence=++v->sequence,.issued_us=now_us,
                .expires_us=now_us+APP_EXPRESSION_INTENT_TTL_MS*1000U,
                .value=wrap(v->music_anchor+(float)axis[1]*v->config.yaw_full_scale_deg/1000.0f),
                .limit_permille=(!axis[0]&&!axis[1]&&!axis[2])?0:APP_MOTOR_CONTROL_MANUAL_MAX},
            .lift_permille=axis[0],.thrust_permille=axis[2]};
    }
    if (!v->command.request.generation) v->command.request.generation=v->generation;
    (void)app_motor_motion_submit(v->motor,&v->command);
}

void ui_body_control_suspend_for_navigation(ui_body_control_t *v)
{
    if (!v) return;
    if (ui_body_control_actions_enabled(v)) v->session=UI_BODY_SUSPENDED;
    ui_body_control_stop(v);
}

esp_gsp_err_t ui_body_control_tick(ui_body_control_t *v, bool page, bool profile_page)
{
    if (!page && !profile_page) { v->editing=false; return ESP_GSP_OK; }
    (void)app_motor_control_read(v->motor,&v->safety);
#define SET(call) do { esp_gsp_err_t err=(call); if (err!=ESP_GSP_OK) return err; } while(0)
    if (page) {
        app_motor_control_manual_snapshot_t manual={0};
        app_peripherals_snapshot_t air={0};
        (void)app_motor_control_read_manual(v->motor,&manual);
        if (v->peripherals) (void)app_peripherals_read(v->peripherals,&air);
        const char *status=v->safety.emergency_stop_latched ? "急停已锁定" :
            v->snapshot.environment.head_blocked ? "手动抬头 · 请回平视" :
            v->snapshot.environment.altitude_sensor_ready && !v->snapshot.environment.altitude_valid ?
                "等待高度基准" :
            v->choreography.view.active ? "动作中 · 等待到位" :
            v->choreography.view.state==APP_BODY_ACT_TIMEOUT ? "动作未到位 · 已停止" :
            v->choreography.view.state==APP_BODY_ACT_DATA ? "动作中断 · 重新点选" :
            v->session==UI_BODY_FAILED ? "启动未成功 · 检查姿态" :
            ui_body_control_actions_enabled(v) ? (ui_body_control_actions_active(v) ?
                (v->snapshot.arbitration.target_valid ? "动作中" : "动作已开启") : "动作准备中") :
            v->saved.error!=APP_SETTINGS_OK ? "点安装 · 重新保存" :
            !v->saved.saved ? "正在保存安装参数" :
            !app_motion_profile_ready(&v->snapshot.profile) ? "先完成安装标定" :
            !v->snapshot.attitude.valid || v->snapshot.attitude.age_us>=100000U ? "等待姿态数据" :
            fabsf(v->snapshot.attitude.roll_deg)>60 || fabsf(v->snapshot.attitude.pitch_deg)>60 ?
                "请按安装方向摆正主机" :
            !v->snapshot.attitude.heading_valid ? "等待方向稳定" :
            v->snapshot.timed_out ? "动作已停 · 请重新启动" : "动作关闭 · 已校准";
        if (strcmp(status,v->shown_status)) {
            SET(gsp_airboat_body_status_set_text(v->ui,status));
            snprintf(v->shown_status,sizeof(v->shown_status),"%s",status);
        }
        if (v->snapshot.attitude.valid)
            snprintf(v->line,sizeof(v->line),"航向 %+.1f° · 横滚 %+.1f° · 俯仰 %+.1f°",
                (double)v->snapshot.attitude.yaw_deg,(double)v->snapshot.attitude.roll_deg,
                (double)v->snapshot.attitude.pitch_deg);
        else snprintf(v->line,sizeof(v->line),"板载 IMU · 等待姿态");
        if (strcmp(v->line,v->shown_pose)) {
            SET(gsp_airboat_body_pose_set_text(v->ui,v->line));
            snprintf(v->shown_pose,sizeof(v->shown_pose),"%s",v->line);
        }
        const int drive[3]={
            (int)manual.applied_motor[0].input_a_permille-(int)manual.applied_motor[0].input_b_permille,
            (int)manual.applied_motor[1].input_a_permille-(int)manual.applied_motor[1].input_b_permille,
            (int)manual.applied_motor[2].input_a_permille-(int)manual.applied_motor[2].input_b_permille,
        };
        if (air.altitude_valid)
            snprintf(v->line,sizeof(v->line),"M1 %+.0f%% · M2 %+.0f%% · M3 %+.0f%% · 升降 %+.1fcm",
                drive[0]/10.0,drive[1]/10.0,drive[2]/10.0,(double)air.altitude_cm);
        else snprintf(v->line,sizeof(v->line),"M1 %+.0f%% · M2 %+.0f%% · M3 %+.0f%% · 高度等待",
            drive[0]/10.0,drive[1]/10.0,drive[2]/10.0);
        if (strcmp(v->line,v->shown_output)) {
            SET(gsp_airboat_body_output_set_text(v->ui,v->line));
            snprintf(v->shown_output,sizeof(v->shown_output),"%s",v->line);
        }
        const char *primary=v->safety.emergency_stop_latched ? "复位" :
            ui_body_control_actions_enabled(v) ? "停止动作" :
            ui_body_control_needs_installation(v) ? "安装标定" : "开始动作";
        if (v->shown_primary!=primary) {
            SET(gsp_airboat_body_prepare_set_text(v->ui,primary));
            v->shown_primary=primary;
        }
        /* GSP enable changes reset an in-progress press; update on edges only. */
        const bool quick_actions=ui_body_control_actions_active(v);
        if (v->shown_enabled!=quick_actions) {
            SET(gsp_airboat_body_look_set_enabled(v->ui,quick_actions));
            SET(gsp_airboat_body_wag_set_enabled(v->ui,quick_actions));
            SET(gsp_airboat_body_bubble_set_enabled(v->ui,quick_actions));
            SET(gsp_airboat_body_peek_set_enabled(v->ui,quick_actions));
            v->shown_enabled=quick_actions;
        }
    }
    if (profile_page) {
        if (!v->editing) { v->draft=v->saved.profile; v->editing=true; }
        static const char *const mounts[]={"屏幕朝上 · USB 朝前","屏幕朝上 · USB 朝右",
            "屏幕朝前 · USB 朝下","屏幕朝前 · USB 朝上"};
        SET(gsp_airboat_mount_value_set_text(v->ui,mounts[v->draft.mount]));
        for (unsigned i=0;i<3;++i) {
            snprintf(v->line,sizeof(v->line),"M%u   %s",i+1,i==1 ? "上下" : i==2 ? "前后" :
                v->draft.yaw_mix[i]>0 ? "正向" : v->draft.yaw_mix[i]<0 ? "反向" : "不参与");
            if (i==0) SET(gsp_airboat_mix1_set_text(v->ui,v->line));
            if (i==1) SET(gsp_airboat_mix2_set_text(v->ui,v->line));
            if (i==2) SET(gsp_airboat_mix3_set_text(v->ui,v->line));
            snprintf(v->line,sizeof(v->line),"%u%%",v->draft.minimum[i]/10);
            if (i==0) SET(gsp_airboat_min1_set_text(v->ui,v->line));
            if (i==1) SET(gsp_airboat_min2_set_text(v->ui,v->line));
            if (i==2) SET(gsp_airboat_min3_set_text(v->ui,v->line));
            snprintf(v->line,sizeof(v->line),"%u%%",v->draft.limit[i]/10);
            if (i==0) SET(gsp_airboat_cap1_set_text(v->ui,v->line));
            if (i==1) SET(gsp_airboat_cap2_set_text(v->ui,v->line));
            if (i==2) SET(gsp_airboat_cap3_set_text(v->ui,v->line));
        }
        SET(gsp_airboat_profile_save_set_text(v->ui,v->saved.error!=APP_SETTINGS_OK ? "点此重新保存" :
            !v->saved.saved ? "正在保存" :
            profile_equal(&v->draft,&v->saved.profile) && v->saved.profile.calibrated ?
            "标定已保存" : "确认方向 · 保存标定"));
    }
    return ESP_GSP_OK;
#undef SET
}

void ui_body_control_event(ui_body_control_t *v, const esp_gsp_event_t *event, bool profile_page)
{
    if (profile_page) {
        bool changed=false;
        if (gsp_airboat_event_is_mount_cycle(event)) { v->draft.mount=(v->draft.mount+1)%APP_MOUNT_COUNT; changed=true; }
        const bool mixes[]={gsp_airboat_event_is_mix1(event),gsp_airboat_event_is_mix2(event),gsp_airboat_event_is_mix3(event)};
        const bool mins[]={gsp_airboat_event_is_min1(event),gsp_airboat_event_is_min2(event),gsp_airboat_event_is_min3(event)};
        const bool caps[]={gsp_airboat_event_is_cap1(event),gsp_airboat_event_is_cap2(event),gsp_airboat_event_is_cap3(event)};
        for (unsigned i=0;i<3;++i) {
            if (i==0 && mixes[i]) { v->draft.yaw_mix[i]=v->draft.yaw_mix[i]==0 ? 1000 : v->draft.yaw_mix[i]>0 ? -1000 : 0; changed=true; }
            if (mins[i]) { v->draft.minimum[i]=(v->draft.minimum[i]+100)%(v->draft.limit[i]+100); changed=true; }
            if (caps[i]) {
                v->draft.limit[i]=v->draft.limit[i]>=APP_MOTOR_CONTROL_MANUAL_MAX ?
                    APP_MOTOR_CONTROL_DUTY_STEP : v->draft.limit[i]+APP_MOTOR_CONTROL_DUTY_STEP;
                if (v->draft.minimum[i]>v->draft.limit[i]) v->draft.minimum[i]=v->draft.limit[i];
                changed=true;
            }
        }
        if (changed) v->draft.calibrated=false;
        if (gsp_airboat_event_is_profile_save(event) && v->settings) {
            v->draft.calibrated=true;
            (void)app_motion_profile_adopt_airframe(&v->draft);
            if (!app_motion_profile_ready(&v->draft)) { v->draft.calibrated=false; return; }
            /* Configuration stops the owner first; persistence is asynchronous. */
            if (app_motor_motion_configure(v->motor,&v->draft)==APP_MOTOR_CONTROL_OK)
                (void)app_settings_set_motion(v->settings,&v->draft);
        }
        return;
    }
    if (gsp_airboat_event_is_body_estop(event)) {
        (void)app_motor_control_post(v->motor,APP_MOTOR_CONTROL_ACTION_ESTOP); return;
    }
    if (gsp_airboat_event_is_body_prepare(event)) {
        if (v->safety.emergency_stop_latched) (void)app_motor_control_post(v->motor,APP_MOTOR_CONTROL_ACTION_CLEAR_ESTOP);
        else if (ui_body_control_actions_enabled(v)) (void)ui_body_control_set_actions(v,false,false);
        else if (!ui_body_control_needs_installation(v) &&
            profile_equal(&v->saved.profile,&v->snapshot.profile))
            (void)ui_body_control_set_actions(v,true,true);
        return;
    }
    uint8_t test=0;
    if (gsp_airboat_event_is_body_look(event)) test=3;
    if (gsp_airboat_event_is_body_wag(event)) test=4;
    if (gsp_airboat_event_is_body_bubble(event)) test=5;
    if (gsp_airboat_event_is_body_peek(event)) test=6;
    if (test && ui_body_control_actions_active(v)) {
        ++v->generation;
        v->choreography_owned=false;
        const app_body_act_input_t in=choreography_input(v,true);
        v->choreography_page=true;
        if(!app_body_choreography_start(&v->choreography,(app_body_act_t)(test-3),false,&in,
            app_airboat_clock_now_us()))v->choreography_page=false;
    }
}
