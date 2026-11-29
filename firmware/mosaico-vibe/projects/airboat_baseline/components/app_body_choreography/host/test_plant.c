// SPDX-License-Identifier: Apache-2.0
/* Deterministic inertial plant; production sequencer, estimator, arbiter,
 * motor output and safety are linked unchanged. Only the physical HAL is fake. */
#include "app_body_choreography.h"
#include "app_motor_control_core.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
static app_motor_control_core_t c;
static app_body_choreography_t sequence;
static app_imu_snapshot_t imu;
static app_motor_motion_command_t command;
static uint64_t now;
static float rate,height,speed;
static unsigned serial;
static void step(bool stalled)
{
    const float dt=.02f,r=3*.01745329252f,p=-40*.01745329252f;
    rate+=((stalled?0:-c.manual.requested[0]*.02f)-rate)*dt/.45f;
    speed+=((stalled?0:c.manual.requested[1]*.02f)-speed)*dt/.6f;
    height+=speed*dt;now+=20000;
    imu=(app_imu_snapshot_t){.valid=true,.state=APP_IMU_RUNNING,.timestamp_us=now,
        .sample_count=++serial,.accel_g={cosf(p)*sinf(r),cosf(p)*cosf(r),sinf(p)},
        .gyro_dps={-sinf(r)*cosf(p)*rate,-cosf(r)*cosf(p)*rate,-sinf(p)*rate}};
    c.motion.view.environment=(app_motor_environment_t){.altitude_sensor_ready=true,
        .altitude_valid=true,.sampled_us=now,.altitude_cm=height,.vertical_speed_cm_s=speed};
    motor_motion_sample(&c,&imu,now);
    if(c.manual.enabled) {
        const app_body_act_input_t input={.attitude=&c.motion.view.attitude,.allowed=true,
            .height_valid=true,.height_sample_us=now,.height_cm=height,.vertical_speed_cm_s=speed};
        app_body_choreography_tick(&sequence,&input,now);
        const app_body_act_output_t *a=&sequence.view;
        command=(app_motor_motion_command_t){.epoch=c.manual.epoch,.issued_us=now,
            .request={.generation=2,.active=a->active,
                .target={.mode=APP_FLIGHT_EXPRESSIVE_HEADING,.epoch=c.motion.view.attitude.epoch,
                    .sequence=serial,.issued_us=now,.expires_us=now+100000,
                    .value=a->yaw_deg,.limit_permille=a->yaw_enabled?1000:0},
                .height_target_valid=a->active && a->height_enabled,.height_target_cm=a->height_cm}};
        assert(motor_motion_submit(&c,&command,now));
    }
    motor_motion_tick(&c,now);
    assert(app_motor_control_core_tick(&c,(uint32_t)(now/1000))==APP_MOTOR_CONTROL_OK);
}
int main(void)
{
    for(unsigned action=0;action<APP_BODY_ACT_COUNT;++action) {
        if(c.safety)app_motor_control_core_deinit(&c);
        assert(app_motor_control_core_init(&c,1000)==APP_MOTOR_CONTROL_OK);
        app_motion_profile_t p;app_motion_profile_default(&p);
        p.mount=APP_MOUNT_SCREEN_FORWARD_USB_DOWN;p.calibrated=true;p.yaw_mix[0]=-1000;
        p.neutral_roll_deg=3;p.neutral_pitch_deg=-40;
        for(unsigned i=0;i<3;++i){p.minimum[i]=300;p.limit[i]=1000;}
        assert(motor_motion_configure(&c,&p));now=1000000;rate=height=speed=0;serial=0;
        sequence=(app_body_choreography_t){0};
        for(unsigned i=0;i<10;++i)step(true);
        assert(c.motion.view.attitude.valid && fabsf(c.motion.view.attitude.pitch_deg)<.01f);
        assert(motor_motion_prepare(&c,c.manual.epoch,now));
        const app_body_act_input_t input={.attitude=&c.motion.view.attitude,.allowed=true,
            .height_valid=true,.height_sample_us=now};
        assert(app_body_choreography_start(&sequence,(app_body_act_t)action,false,&input,now));
        unsigned max_stage=0;bool full=false;
        for(unsigned i=0;i<4300 && sequence.view.active;++i) {
            step(i<500); /* Ten seconds blocked: old time-only recipes would finish. */
            if(i==499)assert(sequence.view.active && sequence.view.stage==1);
            if(sequence.view.stage>max_stage)max_stage=sequence.view.stage;
            full|=abs(c.manual.requested[action==APP_BODY_ACT_BUBBLE?1:0])==1000;
        }
        if(sequence.view.state!=APP_BODY_ACT_COMPLETE)
            printf("failed action %u state %u stage %u yaw %.2f goal %.2f h %.2f goal %.2f\n",
                action,sequence.view.state,sequence.view.stage,c.motion.view.attitude.yaw_deg,
                sequence.view.yaw_deg,height,sequence.view.height_cm);
        assert(sequence.view.state==APP_BODY_ACT_COMPLETE && max_stage>=4 && full);
        assert(c.motion.view.prepared);
        printf("PASS inertial plant action=%u measured stages=%u elapsed=%.2fs yaw=%.2f h=%.2f\n",
            action,max_stage,(now-1200000)/1000000.0,c.motion.view.attitude.yaw_deg,height);
    }
    app_motor_control_core_deinit(&c);return 0;
}
