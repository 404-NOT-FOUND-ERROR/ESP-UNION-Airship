// SPDX-License-Identifier: Apache-2.0
#include "ui_follow_control.h"
#include <math.h>
#include <string.h>
#include <stdio.h>
#include "app_airboat_clock.h"
#ifdef ESP_PLATFORM
#include "esp_log.h"
#endif
const char *ui_follow_control_issue_text(ui_follow_issue_t issue)
{
    static const char *const text[]={"可以跟随","外设服务未就绪","安装方向正在保存",
        "请先保存电机安装标定","请确认镜头朝向","请确认舵机抬头方向",
        "请到控制→动作→安装保存三路电机配置，M3用于前后推进",
        "舵机控制板未连接","等待气压高度恢复","舵机回中未启动",
        "安装标定读取失败 · 请返回后重试","外设状态读取失败 · 请检查外设检测页",
        "人物检测丢失 · 推进已停止","相机中断 · 推进已停止",
        "姿态数据异常 · 推进已停止","舵机未到位 · 推进已停止",
        "电机准备超时 · 推进已停止","电机准备中断 · 推进已停止",
        "飞控未接收指令 · 推进已停止","跟随条件变化 · 推进已停止",
        "舵机控制板中断 · 推进已停止","气压高度失效 · 推进已停止"};
    return issue>=UI_FOLLOW_READY && issue<=UI_FOLLOW_HEIGHT_LOST?text[issue]:"跟随未启动";
}
void ui_follow_control_init(ui_follow_control_t *s,ui_body_control_t *body)
{memset(s,0,sizeof(*s));s->body=body;}
bool ui_follow_control_enabled(const ui_follow_control_t *s)
{return s && s->phase!=UI_FOLLOW_OFF && s->phase!=UI_FOLLOW_FAILED;}
void ui_follow_control_stop(ui_follow_control_t *s)
{
    if(!s || !s->body)return;
    const bool active=ui_follow_control_enabled(s);
    s->phase=UI_FOLLOW_OFF;app_visual_follow_stop(&s->core);
    if(active) {
        (void)ui_body_control_set_actions(s->body,false,false);
        app_peripherals_cancel_head(s->body->peripherals);
    }
}
static void fail(ui_follow_control_t *s,ui_follow_issue_t reason)
{
    if(!s)return;
    const ui_follow_phase_t phase=s->phase;
    s->issue=reason;
#ifdef ESP_PLATFORM
    ESP_LOGW("airboat_follow","stopped issue=%u phase=%u visual=%u pca=%u height=%u prepared=%u",
        (unsigned)reason,(unsigned)phase,(unsigned)s->core.state,(unsigned)s->head.pca,
        s->head.altitude_valid,s->body?s->body->snapshot.prepared:false);
#endif
    ui_follow_control_stop(s);s->phase=UI_FOLLOW_FAILED;
}
bool ui_follow_control_start(ui_follow_control_t *s,uint32_t now)
{
    if(!s || !s->body)return false;
    s->issue=UI_FOLLOW_MISSING;
    s->head=(app_peripherals_snapshot_t){0};
    if(!s->body->peripherals)return false;
    if(ui_follow_control_enabled(s)){s->issue=UI_FOLLOW_READY;return true;}
    ui_body_control_t *b=s->body;
    if(app_settings_read_motion(b->settings,&b->saved)!=APP_SETTINGS_OK) {
        s->issue=UI_FOLLOW_SETTINGS_READ;
        return false;
    }
    if(!b->saved.saved) { s->issue=UI_FOLLOW_SAVE; return false; }
    if(!app_motion_profile_ready(&b->saved.profile)) { s->issue=UI_FOLLOW_INSTALL; return false; }
    s->issue=!b->saved.profile.follow_camera?UI_FOLLOW_CAMERA_DIRECTION:
        !b->saved.profile.follow_head?UI_FOLLOW_HEAD_DIRECTION:
        !b->saved.profile.limit[2] || b->saved.profile.yaw_mix[2]?UI_FOLLOW_THRUST:UI_FOLLOW_READY;
    if(s->issue!=UI_FOLLOW_READY)return false;
    if(app_peripherals_read(b->peripherals,&s->head)!=ESP_OK) {
        s->issue=UI_FOLLOW_PERIPHERAL_READ;
        return false;
    }
    const uint64_t stamp=app_airboat_clock_now_us();
    s->issue=s->head.pca!=APP_PERIPHERAL_READY?UI_FOLLOW_PCA:
        !s->head.altitude_valid || !s->head.sampled_us ||
        stamp<s->head.sampled_us || stamp-s->head.sampled_us>=350000U?UI_FOLLOW_HEIGHT:UI_FOLLOW_READY;
    if(s->issue!=UI_FOLLOW_READY)return false;
    (void)ui_body_control_set_actions(b,false,false);
    app_visual_follow_start(&s->core);s->sequence=0;s->was_prepared=false;
    s->started_ms=s->changed_ms=now;s->phase=UI_FOLLOW_CENTER;s->target_head=0;
    s->settled_since_ms=s->preparing_since_ms=0;
    s->requested_head=app_peripherals_request_follow_head(b->peripherals,0);
    if(!s->requested_head){fail(s,UI_FOLLOW_HEAD_START);return false;}
    return true;
}
static bool prepare(ui_follow_control_t *s,uint32_t now)
{
    ui_body_control_t *b=s->body;
    if(!b->snapshot.prepared) {
        if(s->was_prepared){fail(s,UI_FOLLOW_PREPARE_LOST);return false;}
        if(!s->preparing_since_ms)s->preparing_since_ms=now;
        if(now-s->preparing_since_ms>2500U){fail(s,UI_FOLLOW_PREPARE_TIMEOUT);return false;}
        if(b->session!=UI_BODY_STARTING && !ui_body_control_set_actions(b,true,true))return false;
        return false;
    }
    s->was_prepared=true;return true;
}
void ui_follow_control_tick(ui_follow_control_t *s,const ui_presence_t *camera,bool allowed,
    uint64_t now_us)
{
    if(!ui_follow_control_enabled(s))return;
    ui_body_control_t *b=s->body;
    const uint32_t now=(uint32_t)(now_us/1000U);
    if(!allowed){fail(s,UI_FOLLOW_CONTEXT_STOP);return;}
    if(app_peripherals_read(b->peripherals,&s->head)!=ESP_OK){fail(s,UI_FOLLOW_PERIPHERAL_READ);return;}
    if(s->head.pca!=APP_PERIPHERAL_READY){fail(s,UI_FOLLOW_PCA_LOST);return;}
    if(s->head.servo==APP_SERVO_FAILED){fail(s,UI_FOLLOW_HEAD_TIMEOUT);return;}
    if(!s->head.altitude_valid || !s->head.sampled_us || now_us<s->head.sampled_us ||
        now_us-s->head.sampled_us>=350000U){fail(s,UI_FOLLOW_HEIGHT_LOST);return;}
    if(s->phase==UI_FOLLOW_CENTER || s->phase==UI_FOLLOW_HEAD) {
        if(now-s->changed_ms>4000U) {
            const bool head_incomplete=!s->head.head_follow || !s->head.head_settled ||
                s->head.servo==APP_SERVO_RUNNING;
            fail(s,head_incomplete?UI_FOLLOW_HEAD_TIMEOUT:UI_FOLLOW_POSTURE);return;
        }
        if(!s->head.head_follow || !s->head.head_settled)return;
        const app_flight_snapshot_t *pose=&b->snapshot.attitude;
        bool still=pose->valid && pose->age_us<100000U && fabsf(pose->roll_deg)<=25 && fabsf(pose->pitch_deg)<=25;
        for(unsigned i=0;i<3;++i)still=still && fabsf(pose->gyro_body_dps[i])<8;
        if(!still){s->settled_since_ms=0;return;}
        if(!s->settled_since_ms)s->settled_since_ms=now;
        if(now-s->settled_since_ms<400U)return;
        /* Follow owns the prepared action session, even before the first
         * person box arrives. This makes the mode visible and lets the
         * motor owner accept the first visual command without a race. */
        if(!prepare(s,now))return;
        s->phase=UI_FOLLOW_ACQUIRE;s->changed_ms=now;s->preparing_since_ms=0;
        if(s->core.head_wait)app_visual_follow_head_settled(&s->core,now);
    }
    if(s->phase==UI_FOLLOW_RUN && (!b->snapshot.attitude.valid || b->snapshot.attitude.age_us>=100000U)) {
        fail(s,UI_FOLLOW_POSTURE);return;
    }
    if(camera && camera->camera && !camera->closing) {
        const app_vision_result_t *f=&camera->frame.latest;
        unsigned n=f->box_count<APP_PERSON_FOLLOW_BOX_CAPACITY?f->box_count:APP_PERSON_FOLLOW_BOX_CAPACITY;
        for(unsigned i=0;i<n;++i)s->boxes[i]=(app_person_follow_rect_t){
            f->boxes[i].x1,f->boxes[i].y1,f->boxes[i].x2,f->boxes[i].y2};
        app_visual_follow_update(&s->core,f->camera_epoch,f->sequence,(uint64_t)f->acquired_after_us,
            f->width,f->height,s->boxes,(uint8_t)n,now_us,&s->output);
    } else {
        s->output=(app_visual_follow_output_t){0};
        if(s->core.state==APP_VISUAL_TRACK){fail(s,UI_FOLLOW_CAMERA_LOST);return;}
    }
    if(s->core.state==APP_VISUAL_LOST){fail(s,UI_FOLLOW_TARGET_LOST);return;}
    if(s->output.head_request) {
        (void)ui_body_control_set_actions(b,false,false);s->was_prepared=false;
        s->target_head=s->output.head_degrees*(b->saved.profile.follow_head==1?1:-1);
        s->requested_head=app_peripherals_request_follow_head(b->peripherals,s->target_head);
        s->phase=UI_FOLLOW_HEAD;s->changed_ms=now;
        s->settled_since_ms=0;
        if(!s->requested_head)fail(s,UI_FOLLOW_HEAD_START);
        return;
    }
    if(!s->output.tracking) {
        /* Initial acquisition remains armed and stationary until one person
         * is visible. Actual loss of an acquired target still fails closed. */
        if(!prepare(s,now))return;
        if(b->snapshot.prepared) {
            s->command=(app_motor_motion_command_t){.epoch=b->snapshot.epoch,.issued_us=now_us,
                .pause=true,.follow_mode=true};
            if(app_motor_motion_submit(b->motor,&s->command)!=APP_MOTOR_CONTROL_OK) {
                fail(s,UI_FOLLOW_MOTOR_REJECTED);return;
            }
        }
        return;
    }
    if(!prepare(s,now))return;
    s->phase=UI_FOLLOW_RUN;
    float yaw=b->snapshot.attitude.yaw_deg+s->output.yaw_offset_deg*(b->saved.profile.follow_camera==1?1:-1);
    if(yaw>180)yaw-=360;
    if(yaw< -180)yaw+=360;
    uint64_t expires=now_us+200000U;
    if(expires>s->output.visual_expires_us)expires=s->output.visual_expires_us;
    s->command=(app_motor_motion_command_t){.epoch=b->snapshot.epoch,.issued_us=now_us,
        /* Follow owns propulsion independently of dialogue. New visual frames,
         * fresh IMU/height and the motor heartbeat remain mandatory throughout. */
        .pause=expires<=now_us,.follow_mode=true,
        .request={.generation=s->core.generation,.active=true,
            .target={.mode=APP_FLIGHT_HEADING,.epoch=b->snapshot.attitude.epoch,
                .sequence=++s->sequence,.issued_us=now_us,.expires_us=expires,
                .value=yaw,.limit_permille=s->output.yaw_offset_deg==0?0:500},
            .thrust_permille=(int16_t)(s->output.thrust_permille*(b->saved.profile.follow_camera==1?1:-1))}};
    if(app_motor_motion_submit(b->motor,&s->command)!=APP_MOTOR_CONTROL_OK)
        fail(s,UI_FOLLOW_MOTOR_REJECTED);
}
const char *ui_follow_control_status(const ui_follow_control_t *s)
{
    if(s->phase==UI_FOLLOW_FAILED)return ui_follow_control_issue_text(s->issue);
    if(s->phase==UI_FOLLOW_CENTER || s->phase==UI_FOLLOW_HEAD)return "正在抬头对准";
    if(s->phase==UI_FOLLOW_ACQUIRE)return "动作已准备 · 等你入镜";
    if(s->phase==UI_FOLLOW_RUN)return "跟随中";
    return NULL;
}
app_voice_device_reply_t ui_follow_control_apply(void *context,const app_voice_device_request_t *r)
{
    ui_follow_control_t *s=context;app_voice_device_reply_t reply={0};
    if(!s || !r || r->relative || r->value<0 || r->value>5)return reply;
    if(!r->value) {
        ui_follow_control_stop(s);reply.ok=true;
        snprintf(reply.text,sizeof(reply.text),"Visual follow stopped; propulsion disarmed.");
    } else if(r->value==1) {
        reply.ok=ui_follow_control_start(s,app_airboat_clock_now_ms());
        const char *message=reply.ok?"正在对准镜头，请独自站在镜头前。":ui_follow_control_issue_text(s->issue);
        if(!reply.ok && s->issue==UI_FOLLOW_THRUST) {
            const app_motion_profile_t *p=&s->body->saved.profile;
            if(!p->limit[2])
                message="M3前后推进上限为0。请到「控制→动作→安装」设置上限并保存，系统会配置三路用途。";
            else if(p->yaw_mix[2])
                message="请到「控制→动作→安装」保存，系统会自动配置M1转向、M2升降、M3前后推进。";
        }
        snprintf(reply.text,sizeof(reply.text),"%s",message);
#ifdef ESP_PLATFORM
        ESP_LOGI("airboat_follow","start ok=%u reason=%u saved=%u camera=%u up=%u m3_mix=%d m3_limit=%u pca=%u height=%u",
            reply.ok,s->issue,s->body->saved.saved,s->body->saved.profile.follow_camera,
            s->body->saved.profile.follow_head,(int)s->body->saved.profile.yaw_mix[2],
            (unsigned)s->body->saved.profile.limit[2],s->head.pca,s->head.altitude_valid);
#endif
    } else {
        if(ui_follow_control_enabled(s) || s->body->snapshot.prepared)return reply;
        app_settings_motion_t latest;
        if(app_settings_read_motion(s->body->settings,&latest)!=APP_SETTINGS_OK)return reply;
        app_motion_profile_t p=latest.profile;
        if(r->value<=3)p.follow_camera=(uint8_t)(r->value-1);
        else p.follow_head=(uint8_t)(r->value-3);
        reply.ok=app_settings_set_motion(s->body->settings,&p)==APP_SETTINGS_OK;
        if(reply.ok)(void)app_motor_motion_configure(s->body->motor,&p);
        snprintf(reply.text,sizeof(reply.text),reply.ok?"Follow orientation requested for saving; no movement.":"Orientation was not saved.");
    }
    return reply;
}
