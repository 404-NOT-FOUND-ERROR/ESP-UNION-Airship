// SPDX-License-Identifier: Apache-2.0
#include "app_motor_control_core.h"
#include <math.h>
#include <string.h>

#define MOTION_HEARTBEAT_US 150000U
#define PLAY_BREAKAWAY_PERMILLE 300U
#define HEIGHT_FRESH_US 350000U
#define HEIGHT_MAX_OFFSET_CM 50.0f
#define HEIGHT_MAX_SPEED_CM_S 20.0f
#define HEIGHT_CORRECTION_MAX 400.0f
#define HEIGHT_CORRECTION_DEADBAND 100.0f
#define HEIGHT_ERROR_DEADBAND_CM 4.0f
#define HEIGHT_RATE_DEADBAND_CM_S 1.5f
#define HEIGHT_POSITION_GAIN 8.0f
#define HEIGHT_RATE_GAIN 18.0f
#define EXPRESSIVE_HEIGHT_SPEED_CM_S 12.0f
#define EXPRESSIVE_HEIGHT_RATE_GAIN 95.0f

static bool height_fresh(const app_motor_environment_t *e,uint64_t now_us)
{
    return e->altitude_valid && e->sampled_us && e->sampled_us<=now_us &&
        now_us-e->sampled_us<HEIGHT_FRESH_US && isfinite(e->altitude_cm) &&
        isfinite(e->vertical_speed_cm_s) && fabsf(e->vertical_speed_cm_s)<300.0f;
}

static bool quiet_attitude(const app_flight_snapshot_t *s)
{
    if (fabsf(s->roll_deg)>25.0f || fabsf(s->pitch_deg)>25.0f ||
        !isfinite(s->yaw_rate_dps) || fabsf(s->yaw_rate_dps)>45.0f) return false;
    for (unsigned i=0;i<3;++i)
        if (!isfinite(s->gyro_body_dps[i]) || fabsf(s->gyro_body_dps[i])>45.0f) return false;
    return true;
}

static bool update_height_output(app_motor_motion_core_t *m, uint64_t now_us,
    float commanded_lift, const app_motion_snapshot_t *target, int16_t *out)
{
    const app_motor_environment_t *e=&m->view.environment;
    if (!out || !height_fresh(e,now_us) || m->view.profile.yaw_mix[1]) return false;
    m->height_required=true;
    if (!m->height_target_initialized) {
        m->height_anchor_cm=e->altitude_cm;
        m->view.height_target_cm=m->height_anchor_cm;
        m->height_target_initialized=true;
    }
    const float dt=now_us>=m->height_updated_us ?
        fminf((float)(now_us-m->height_updated_us)/1000000.0f,0.05f) : 0.0f;
    m->height_updated_us=now_us;
    const bool expressive=target && target->height_target_valid;
    if(expressive)m->view.height_target_cm=target->height_target_cm;
    else m->view.height_target_cm+=commanded_lift/1000.0f*HEIGHT_MAX_SPEED_CM_S*dt;
    m->view.height_target_cm=fmaxf(m->height_anchor_cm-HEIGHT_MAX_OFFSET_CM,
        fminf(m->height_anchor_cm+HEIGHT_MAX_OFFSET_CM,m->view.height_target_cm));
    const float error=m->view.height_target_cm-e->altitude_cm;
    m->view.height_error_cm=error;
    float rate=e->vertical_speed_cm_s;
    if(expressive) {
        const float desired=fmaxf(-EXPRESSIVE_HEIGHT_SPEED_CM_S,
            fminf(EXPRESSIVE_HEIGHT_SPEED_CM_S,error*0.8f));
        float correction=(desired-rate)*EXPRESSIVE_HEIGHT_RATE_GAIN;
        if(fabsf(error)<=6.0f && fabsf(rate)<=5.0f)correction=0;
        *out=(int16_t)fmaxf(-(float)APP_FLIGHT_OUTPUT_MAX,
            fminf((float)APP_FLIGHT_OUTPUT_MAX,correction));
        m->view.height_holding=true;m->view.lift_output=*out;return true;
    }
    if (fabsf(error)<HEIGHT_ERROR_DEADBAND_CM && fabsf(rate)<HEIGHT_RATE_DEADBAND_CM_S) rate=0.0f;
    float correction=HEIGHT_POSITION_GAIN*error-HEIGHT_RATE_GAIN*rate;
    correction=fmaxf(-HEIGHT_CORRECTION_MAX,fminf(HEIGHT_CORRECTION_MAX,correction));
    if (fabsf(correction)<HEIGHT_CORRECTION_DEADBAND) correction=0.0f;
    *out=(int16_t)fmaxf(-(float)APP_FLIGHT_OUTPUT_MAX,
        fminf((float)APP_FLIGHT_OUTPUT_MAX,commanded_lift+correction));
    m->view.height_holding=true;
    m->view.lift_output=*out;
    return true;
}

bool motor_motion_init(app_motor_motion_core_t *m)
{
    app_motion_profile_default(&m->view.profile);
    app_motion_profile_flight(&m->view.profile,&m->flight_config);
    app_motion_config_t config;
    app_motion_default_config(&config);
    /* Withdraw the current body episode on a strong swing, without dropping
     * preparation. The independent 60-degree hard stop below still disarms. */
    config.max_tilt_deg=25.0f;
    config.limit_permille=APP_MOTOR_CONTROL_MANUAL_MAX;
    if (app_flight_create(&m->flight_config,&m->flight) &&
        app_motion_arbiter_create(&config,&m->arbiter)) return true;
    motor_motion_deinit(m);
    return false;
}

void motor_motion_deinit(app_motor_motion_core_t *m)
{
    app_flight_destroy(&m->flight);
    app_motion_arbiter_destroy(&m->arbiter);
}

bool motor_motion_configure(app_motor_control_core_t *c, const app_motion_profile_t *p)
{
    if (!app_motion_profile_valid(p)) return false;
    app_motor_control_core_stop(c);
    app_motion_profile_flight(p,&c->motion.flight_config);
    /* Reconfiguration happens with outputs stopped, never on each sample. */
    app_flight_handle_t replacement=NULL;
    if (!app_flight_create(&c->motion.flight_config,&replacement)) return false;
    app_flight_destroy(&c->motion.flight);
    c->motion.flight=replacement;
    c->motion.view.profile=*p;
    memset(&c->motion.input,0,sizeof(c->motion.input));
    memset(&c->motion.view.attitude,0,sizeof(c->motion.view.attitude));
    return true;
}

bool motor_motion_prepare(app_motor_control_core_t *c, uint32_t epoch, uint64_t now_us)
{
    app_motor_motion_core_t *m=&c->motion;
    if (c->manual.epoch!=epoch || c->manual.enabled || c->bench.enabled || c->bench.fault ||
        !app_motion_profile_ready(&m->view.profile) || !m->view.attitude.valid ||
        !m->view.attitude.heading_valid || m->view.attitude.age_us>=100000U ||
        fabsf(m->view.attitude.roll_deg)>60 || fabsf(m->view.attitude.pitch_deg)>60 ||
        m->view.environment.head_blocked ||
        (m->view.environment.altitude_sensor_ready && !height_fresh(&m->view.environment,now_us) &&
         m->view.profile.yaw_mix[1]==0))
        return false;
    if (!app_motion_arbiter_clear(m->arbiter,now_us) ||
        !app_motion_arbiter_prepare(m->arbiter,APP_MOTION_BODY_MODE,now_us)) return false;
    if (app_motor_control_core_manual_prepare(c)!=APP_MOTOR_CONTROL_OK) return false;
    /* manual_prepare stops the previous ownership before acquiring the driver. */
    if (!app_motion_arbiter_prepare(m->arbiter,APP_MOTION_BODY_MODE,now_us)) {
        app_motor_control_core_stop(c); return false;
    }
    c->manual.source=APP_MOTOR_CONTROL_SOURCE_AUTOMATIC;
    m->input=(app_motor_motion_command_t){.epoch=c->manual.epoch,.issued_us=now_us};
    m->view.timed_out=false;
    m->view.stop_reason=APP_MOTOR_MOTION_STOP_NONE;
    m->view.stop_heartbeat_age_us=0;
    m->view.height_holding=false;
    m->height_updated_us=now_us;
    m->height_target_initialized=false;
    m->height_external_active=false;
    m->height_required=height_fresh(&m->view.environment,now_us) && !m->view.profile.yaw_mix[1];
    if (m->height_required) {
        m->height_anchor_cm=m->view.environment.altitude_cm;
        m->view.height_target_cm=m->height_anchor_cm;
        m->height_target_initialized=true;
    }
    return true;
}

void motor_motion_stop(app_motor_control_core_t *c, uint32_t epoch)
{
    app_motor_motion_core_t *m=&c->motion;
    if (c->manual.epoch==epoch && (c->manual.source==APP_MOTOR_CONTROL_SOURCE_AUTOMATIC ||
        (!c->manual.enabled && !c->bench.enabled)))
        app_motor_control_core_stop(c);
    if (c->manual.source==APP_MOTOR_CONTROL_SOURCE_NONE) {
        m->view.height_holding=false;
        m->view.lift_output=0;
    }
}

bool motor_motion_submit(app_motor_control_core_t *c, const app_motor_motion_command_t *p, uint64_t now_us)
{
    app_motor_motion_core_t *m=&c->motion;
    if (!p || !c->manual.enabled || c->manual.source!=APP_MOTOR_CONTROL_SOURCE_AUTOMATIC ||
        p->epoch!=c->manual.epoch || p->issued_us>now_us ||
        now_us-p->issued_us>=MOTION_HEARTBEAT_US || p->issued_us<m->input.issued_us)
        return false;
    /* An expired UI lease cannot be renewed by a delayed packet. */
    if (now_us-m->input.issued_us>=MOTION_HEARTBEAT_US) {
        app_motor_control_core_stop(c); m->view.timed_out=true;
        m->view.stop_reason=APP_MOTOR_MOTION_STOP_HEARTBEAT;
        const uint64_t age=now_us-m->input.issued_us;
        m->view.stop_heartbeat_age_us=age>UINT32_MAX ? UINT32_MAX : (uint32_t)age;
        return false;
    }
    m->input=*p;
    return true;
}

void motor_motion_sample(app_motor_control_core_t *c, const app_imu_snapshot_t *sample, uint64_t now_us)
{
    c->motion.now_us=now_us;
    const app_motor_environment_t *e=&c->motion.view.environment;
    const bool automatic=c->manual.enabled && c->manual.source==APP_MOTOR_CONTROL_SOURCE_AUTOMATIC;
    if(!automatic)(void)app_flight_set_head_pitch(c->motion.flight,e->head_pitch_deg);
    if(sample && !e->head_blocked)(void)app_flight_update(c->motion.flight,sample,now_us);
    (void)app_flight_read(c->motion.flight,now_us,&c->motion.view.attitude);
}

static void zero_command(app_motor_control_core_t *c, uint32_t now_ms)
{
    const app_motor_safety_command_t zero={0};
    if (app_motor_safety_submit(c->safety,&zero,now_ms)!=APP_MOTOR_SAFETY_OK)
        app_motor_control_core_stop(c);
    memset(c->manual.requested,0,sizeof(c->manual.requested));
    c->manual_command_active=true;
    c->manual_received_ms=now_ms;
    c->manual_valid_for_ms=100;
}

void motor_motion_tick(app_motor_control_core_t *c, uint64_t now_us)
{
    app_motor_motion_core_t *m=&c->motion;
    m->now_us=now_us;
    const bool automatic=c->manual.enabled && c->manual.source==APP_MOTOR_CONTROL_SOURCE_AUTOMATIC;
    if ((c->manual.enabled || c->bench.enabled) && m->view.environment.head_blocked) {
        app_motor_control_core_stop(c);
        m->view.stop_reason=APP_MOTOR_MOTION_STOP_HEAD;
        m->view.timed_out=true;
    }
    if (automatic && m->height_required && !height_fresh(&m->view.environment,now_us)) {
        app_motor_control_core_stop(c);
        m->view.stop_reason=APP_MOTOR_MOTION_STOP_HEIGHT;
        m->view.height_holding=false;
        m->view.timed_out=true;
    }
    if (automatic && (now_us<m->input.issued_us || now_us-m->input.issued_us>=MOTION_HEARTBEAT_US ||
        !m->view.attitude.valid || !m->view.attitude.heading_valid || m->view.attitude.age_us>=100000U ||
        fabsf(m->view.attitude.roll_deg)>60 || fabsf(m->view.attitude.pitch_deg)>60)) {
        m->view.stop_reason=now_us<m->input.issued_us || now_us-m->input.issued_us>=MOTION_HEARTBEAT_US ?
            APP_MOTOR_MOTION_STOP_HEARTBEAT :
            !m->view.attitude.valid || !m->view.attitude.heading_valid || m->view.attitude.age_us>=100000U ?
            APP_MOTOR_MOTION_STOP_ATTITUDE : APP_MOTOR_MOTION_STOP_TILT;
        const uint64_t age=now_us>=m->input.issued_us ? now_us-m->input.issued_us : UINT64_MAX;
        m->view.stop_heartbeat_age_us=age>UINT32_MAX ? UINT32_MAX : (uint32_t)age;
        app_motor_control_core_stop(c);
        m->view.timed_out=true;
    }
    const app_motion_guard_t guard={
        .emergency_stop=c->snapshot.emergency_stop_latched,
        .motion_allowed=c->manual.enabled && c->manual.source==APP_MOTOR_CONTROL_SOURCE_AUTOMATIC,
        .pause_automatic=m->input.pause,
        .manual_source=c->manual.enabled && c->manual.source==APP_MOTOR_CONTROL_SOURCE_PHONE ?
            APP_MOTION_PHONE : c->manual.enabled && c->manual.source==APP_MOTOR_CONTROL_SOURCE_TOUCH ?
            APP_MOTION_TOUCH : APP_MOTION_NONE,
    };
    const app_motion_request_t none={0};
    const app_motion_mode_t wanted=m->input.follow_mode?APP_MOTION_FOLLOW_MODE:APP_MOTION_BODY_MODE;
    if(automatic && m->view.arbitration.mode!=wanted)
        (void)app_motion_arbiter_prepare(m->arbiter,wanted,now_us);
    (void)app_motion_arbiter_update(m->arbiter,&guard,&m->view.attitude,
        m->input.follow_mode?&none:&m->input.request,
        m->input.follow_mode?&m->input.request:&none,now_us,&m->view.arbitration);
    const app_motion_snapshot_t *a=&m->view.arbitration;
    const bool external_height=a->target_valid && a->height_target_valid && !m->input.pause;
    if(m->height_external_active && !external_height)m->height_target_initialized=false;
    m->height_external_active=external_height;
    if (a->cancel_target) app_flight_cancel_target(m->flight,now_us);
    if (a->submit_target && !app_flight_set_target(m->flight,&a->target,now_us)) {
        app_motor_control_core_stop(c);
    }
    (void)app_flight_preview(m->flight,now_us,&m->view.correction);
    m->view.prepared=c->manual.enabled && c->manual.source==APP_MOTOR_CONTROL_SOURCE_AUTOMATIC;
    m->view.epoch=c->manual.epoch;
    if (!m->view.prepared) { m->view.height_holding=false; m->view.lift_output=0; return; }
    const uint32_t now_ms=(uint32_t)(now_us/1000U);
    if (!a->target_valid || m->view.correction.state!=APP_FLIGHT_PREVIEW_READY ||
        m->view.correction.expires_us<=now_us+1000U ||
        (!a->target.limit_permille && !a->lift_permille && !a->thrust_permille && !a->height_target_valid)) {
        int16_t lift=0;
        const bool idle=!m->input.pause && !m->input.request.active && !m->input.follow_mode &&
            a->state!=APP_MOTION_DATA && a->state!=APP_MOTION_INVALID &&
            a->state!=APP_MOTION_EXPIRED && a->state!=APP_MOTION_CLOCK &&
            a->state!=APP_MOTION_SEQUENCE && quiet_attitude(&m->view.attitude);
        const bool hold=(idle || (a->target_valid && !m->input.pause)) &&
            update_height_output(m,now_us,0.0f,NULL,&lift);
        if (!hold) {
            m->view.height_holding=false; m->view.lift_output=0;
            zero_command(c,now_ms); return;
        }
        app_motor_safety_command_t output={0};
        unsigned magnitude=(unsigned)(lift<0 ? -(int)lift : (int)lift);
        if (magnitude && magnitude<PLAY_BREAKAWAY_PERMILLE) magnitude=PLAY_BREAKAWAY_PERMILLE;
        if (magnitude && magnitude<m->view.profile.minimum[1]) magnitude=m->view.profile.minimum[1];
        if (magnitude>m->view.profile.limit[1]) magnitude=m->view.profile.limit[1];
        output.axis[1]=(int16_t)((lift<0 ? -1 : 1)*(int)magnitude);
        if (app_motor_safety_submit(c->safety,&output,now_ms)!=APP_MOTOR_SAFETY_OK) {
            app_motor_control_core_stop(c); return;
        }
        memcpy(c->manual.requested,output.axis,sizeof(output.axis));
        c->manual_received_ms=now_ms;
        c->manual_valid_for_ms=100U;
        c->manual_command_active=true;
        return;
    }
    const app_motor_environment_t *environment=&m->view.environment;
    const bool height=height_fresh(environment,now_us) && !m->view.profile.yaw_mix[1];
    int16_t lift=a->lift_permille;
    if (height) {
        m->height_required=true;
        if (!update_height_output(m,now_us,(float)a->lift_permille,a,&lift)) lift=a->lift_permille;
    }
    m->view.height_holding=height;
    m->view.lift_output=lift;
    app_motor_safety_command_t output={0};
    for (unsigned i=0; i<3; ++i) {
        float value=m->view.correction.yaw_permille*m->view.profile.yaw_mix[i]/1000.0f;
        /* Confirmed installation: M2 positive up, M3 positive forward. A motor
         * configured for yaw is never reused as translation in the same frame. */
        const bool translation=i>0 && m->view.profile.yaw_mix[i]==0;
        if (translation) value=i==1 ? lift : a->thrust_permille;
        const int sign=value<0 ? -1 : 1;
        unsigned magnitude=(unsigned)fabsf(value);
        /* User measured about 30% breakaway. Keep short nonzero play requests
         * effective, then respect the independently saved per-motor cap. */
        if (translation && magnitude && magnitude<PLAY_BREAKAWAY_PERMILLE)
            magnitude=PLAY_BREAKAWAY_PERMILLE;
        if (magnitude && magnitude<m->view.profile.minimum[i]) magnitude=m->view.profile.minimum[i];
        if (magnitude>m->view.profile.limit[i]) magnitude=m->view.profile.limit[i];
        output.axis[i]=(int16_t)(sign*(int)magnitude);
    }
    if (app_motor_safety_submit(c->safety,&output,now_ms)!=APP_MOTOR_SAFETY_OK) {
        app_motor_control_core_stop(c); return;
    }
    memcpy(c->manual.requested,output.axis,sizeof(output.axis));
    /* Preserve the source's absolute deadline through the millisecond adapter. */
    c->manual_received_ms=now_ms;
    c->manual_valid_for_ms=(uint16_t)(m->view.correction.expires_us/1000U-now_us/1000U);
    c->manual_command_active=true;
}
