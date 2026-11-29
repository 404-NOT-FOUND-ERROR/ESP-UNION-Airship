// SPDX-License-Identifier: Apache-2.0
#include "app_motor_control_core.h"
#include "app_motor_control_inbox.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <windows.h>

static app_motor_control_core_t core;
static app_imu_snapshot_t sample;
static uint64_t clock_us;
static app_motor_motion_command_t packet;
static app_motor_motion_snapshot_t public_view;
static app_motor_control_manual_snapshot_t public_manual;

static void step(uint32_t ms, bool fresh)
{
    clock_us+=(uint64_t)ms*1000;
    sample.timestamp_us=fresh ? clock_us : sample.timestamp_us;
    if (fresh) ++sample.sample_count;
    if (core.motion.view.environment.altitude_valid) core.motion.view.environment.sampled_us=clock_us;
    motor_motion_sample(&core,&sample,clock_us);
    motor_motion_tick(&core,clock_us);
    assert(app_motor_control_core_tick(&core,(uint32_t)(clock_us/1000))==APP_MOTOR_CONTROL_OK);
}

static void reset(void)
{
    if (core.safety) app_motor_control_core_deinit(&core);
    clock_us=1000000;
    assert(app_motor_control_core_init(&core,1000)==APP_MOTOR_CONTROL_OK);
    app_motion_profile_t p;
    app_motion_profile_default(&p);
    p.calibrated=true; p.yaw_mix[0]=1000; p.yaw_mix[1]=-1000;
    p.minimum[0]=100; p.limit[0]=200; p.limit[1]=200;
    assert(motor_motion_configure(&core,&p));
    sample=(app_imu_snapshot_t){.valid=true,.state=APP_IMU_RUNNING,.accel_g={0,0,1}};
    for (unsigned i=0;i<4;++i) step(20,true);
    assert(core.motion.view.attitude.valid);
}

static void prepare(void)
{
    assert(motor_motion_prepare(&core,core.manual.epoch,clock_us));
    for (unsigned i=0;i<5;++i) step(10,true);
    assert(core.motion.view.prepared);
}

static void target(uint64_t generation, float degrees, uint32_t ttl_us)
{
    packet=(app_motor_motion_command_t){.epoch=core.manual.epoch,.issued_us=clock_us,
        .request={.generation=generation,.active=true,
            .target={.mode=APP_FLIGHT_HEADING,.epoch=core.motion.view.attitude.epoch,
                .sequence=clock_us,.issued_us=clock_us,.expires_us=clock_us+ttl_us,
                .value=degrees,.limit_permille=300}}};
    assert(motor_motion_submit(&core,&packet,clock_us));
}

static bool zero(void)
{
    for (unsigned i=0;i<3;++i)
        if (core.snapshot.motor[i].input_a_permille || core.snapshot.motor[i].input_b_permille) return false;
    return true;
}

static void profile_contract(void)
{
    app_motion_profile_t p,decoded;
    uint8_t data[APP_MOTION_PROFILE_BYTES];
    app_motion_profile_default(&p);
    assert(!app_motion_profile_ready(&p));
    assert(app_motion_profile_encode(&p,data));
    assert(app_motion_profile_decode(data,&decoded));
    for (unsigned i=0;i<sizeof(data);++i) {
        data[i]^=1; assert(!app_motion_profile_decode(data,&decoded)); data[i]^=1;
    }
    data[2]=255; assert(!app_motion_profile_decode(data,&decoded));
    /* An actual V1 wire record with its own checksum must migrate without losing calibration. */
    data[2]=1;
    uint32_t legacy_crc=UINT32_MAX;
    for(unsigned i=0;i<28;++i){legacy_crc^=data[i];for(unsigned b=0;b<8;++b)
        legacy_crc=(legacy_crc>>1)^(0xEDB88320U & (0U-(legacy_crc&1U)));}
    legacy_crc=~legacy_crc;
    for(unsigned i=0;i<4;++i)data[28+i]=(uint8_t)(legacy_crc>>(8*i));
    assert(app_motion_profile_decode(data,&decoded));
    assert(!decoded.follow_camera && !decoded.follow_head && decoded.limit[0]==300);
    assert(!app_motion_profile_adopt_follow(&decoded,1,2)); /* Never teach an uncalibrated body. */
    decoded.calibrated=true;decoded.yaw_mix[0]=-1000;
    assert(app_motion_profile_adopt_follow(&decoded,1,2));
    assert(decoded.follow_camera==1 && decoded.follow_head==2);
    assert(!app_motion_profile_adopt_follow(&decoded,2,1));
    assert(decoded.follow_camera==1 && decoded.follow_head==2); /* Preserve confirmed changes. */
    p.follow_camera=2;p.follow_head=1;p.neutral_roll_deg=3;p.neutral_pitch_deg=-40;
    assert(app_motion_profile_encode(&p,data) && app_motion_profile_decode(data,&decoded));
    assert(decoded.follow_camera==2 && decoded.follow_head==1 &&
        decoded.neutral_roll_deg==3 && decoded.neutral_pitch_deg==-40);
    p.minimum[0]=301; assert(!app_motion_profile_valid(&p));
    p.minimum[0]=0;
    for (unsigned mount=0;mount<APP_MOUNT_COUNT;++mount) {
        p.mount=(uint8_t)mount;
        app_motion_profile_flight(&p,&core.motion.flight_config);
        app_flight_handle_t f=NULL;
        assert(app_flight_create(&core.motion.flight_config,&f));
        app_flight_destroy(&f);
    }
    p.calibrated=true;p.yaw_mix[0]=-1000;p.yaw_mix[1]=1000;p.yaw_mix[2]=-1000;
    p.limit[0]=700;p.limit[1]=450;p.limit[2]=0;p.minimum[2]=0;
    const uint8_t mount=p.mount;
    assert(app_motion_profile_adopt_airframe(&p));
    assert(p.yaw_mix[0]==-1000 && !p.yaw_mix[1] && !p.yaw_mix[2]);
    assert(p.limit[0]==700 && p.limit[1]==450 && p.limit[2]==700 && p.mount==mount);
    assert(!app_motion_profile_adopt_airframe(&p));
    p.calibrated=false;p.yaw_mix[2]=1000;
    assert(!app_motion_profile_adopt_airframe(&p) && p.yaw_mix[2]==1000);
    puts("motion: versioned profile, corruption checks, limits, rotations and accepted airframe role migration passed");
}

static void prepare_contract(void)
{
    reset();
    core.motion.view.profile.calibrated=false;
    assert(!motor_motion_prepare(&core,core.manual.epoch,clock_us));
    core.motion.view.profile.calibrated=true;
    const uint32_t old=core.manual.epoch;
    motor_motion_stop(&core,old); /* Cancels a not-yet-executed prepare. */
    assert(!motor_motion_prepare(&core,old,clock_us));
    prepare();
    assert(zero());
    puts("motion: default-off, calibration gate, no-start preparation and cancelled queued prepare passed");
}

static void drive_and_expiry(void)
{
    reset(); prepare(); target(1,10,80000); step(10,true);
    assert(core.motion.view.arbitration.target_valid && !zero());
    assert(core.snapshot.motor[0].input_a_permille>0 && core.snapshot.motor[0].input_a_permille<=200);
    assert(core.snapshot.motor[1].input_b_permille>0 && core.snapshot.motor[1].input_b_permille<=200);
    assert(core.snapshot.motor[2].input_a_permille==0 && core.snapshot.motor[2].input_b_permille==0);
    step(70,true); assert(zero());
    target(1,10,80000); step(10,true); assert(zero());
    target(2,10,80000); step(10,true); assert(!zero());
    puts("motion: closed-loop correction, polarity, physical cap, disabled channel, original deadline and no replay passed");
}

static void missing_ui_and_sensor(void)
{
    reset(); prepare(); target(1,10,80000); step(10,true);
    for (unsigned i=0;i<15;++i) step(10,true);
    assert(!core.manual.enabled && zero() && core.motion.view.timed_out);
    assert(core.motion.view.stop_reason==APP_MOTOR_MOTION_STOP_HEARTBEAT);
    assert(core.motion.view.stop_heartbeat_age_us>=150000U);
    packet.issued_us=clock_us;
    assert(!motor_motion_submit(&core,&packet,clock_us));
    reset(); prepare(); target(1,10,200000); step(10,true);
    for (unsigned i=0;i<10;++i) step(10,false);
    assert(!core.manual.enabled && zero());
    step(20,true); assert(!core.manual.enabled && zero());
    assert(core.motion.view.stop_reason==APP_MOTOR_MOTION_STOP_ATTITUDE);
    reset(); prepare(); target(1,10,80000); step(10,true);
    sample.valid=false; step(10,true);
    assert(!core.manual.enabled && zero());
    assert(core.motion.view.stop_reason==APP_MOTOR_MOTION_STOP_ATTITUDE);
    puts("motion: missing UI heartbeat, expired renewal, stale/invalid IMU and no automatic restart passed");
}

static void takeover(void)
{
    reset(); prepare(); target(1,10,80000); step(10,true);
    const uint32_t old=core.manual.epoch;
    assert(app_motor_control_core_apply(&core,APP_MOTOR_CONTROL_ACTION_MANUAL_PREPARE)==APP_MOTOR_CONTROL_OK);
    assert(core.manual.enabled && core.manual.source==APP_MOTOR_CONTROL_SOURCE_TOUCH);
    motor_motion_stop(&core,old);
    assert(core.manual.enabled);
    assert(!motor_motion_prepare(&core,old,clock_us));
    assert(!motor_motion_submit(&core,&packet,clock_us));
    app_motor_control_core_stop(&core);
    prepare();
    const uint32_t auto_epoch=core.manual.epoch;
    assert(app_motor_control_core_apply(&core,APP_MOTOR_CONTROL_ACTION_REMOTE_PREPARE)==APP_MOTOR_CONTROL_OK);
    assert(core.manual.enabled && core.manual.source==APP_MOTOR_CONTROL_SOURCE_PHONE);
    motor_motion_stop(&core,auto_epoch); assert(core.manual.enabled);
    puts("motion: touch/phone takeover and source-scoped late stop/prepare/input rejection passed");
}

static void emergency_and_pause(void)
{
    reset(); prepare(); target(1,10,80000); step(10,true);
    assert(app_motor_control_core_apply(&core,APP_MOTOR_CONTROL_ACTION_ESTOP)==APP_MOTOR_CONTROL_OK);
    step(10,true); assert(zero() && !core.manual.enabled);
    assert(!motor_motion_prepare(&core,core.manual.epoch,clock_us));
    assert(app_motor_control_core_apply(&core,APP_MOTOR_CONTROL_ACTION_CLEAR_ESTOP)==APP_MOTOR_CONTROL_OK);
    step(10,true); assert(!core.manual.enabled);
    prepare(); target(2,10,80000); step(10,true);
    assert(!zero());
    packet.pause=true; packet.issued_us=clock_us;
    assert(motor_motion_submit(&core,&packet,clock_us)); step(10,true); assert(zero());
    packet.pause=false; packet.issued_us=clock_us;
    assert(motor_motion_submit(&core,&packet,clock_us)); step(10,true); assert(zero());
    target(3,10,80000); for (unsigned i=0;i<5;++i) step(10,true); assert(!zero());
    puts("motion: latched E-STOP, explicit reprepare, pause and new episode after pause passed");
}

static void reversal_and_tilt(void)
{
    reset(); prepare(); target(1,10,200000); step(10,true); assert(!zero());
    target(1,-10,200000); step(10,true); assert(zero());
    for (unsigned i=0;i<4;++i) { step(10,true); assert(zero()); }
    step(10,true); assert(core.snapshot.motor[0].input_b_permille>0);
    /* Tilt is independently checked from the owner's published attitude. */
    core.motion.view.attitude.roll_deg=61;
    motor_motion_tick(&core,clock_us);
    assert(app_motor_control_core_tick(&core,(uint32_t)(clock_us/1000))==APP_MOTOR_CONTROL_OK);
    assert(!core.manual.enabled && zero());
    puts("motion: automatic reversal dead time and tilt withdrawal passed");
}

static bool fake_sensor(void *context, app_imu_snapshot_t *out)
{
    (void)context;
    *out=(app_imu_snapshot_t){.valid=true,.state=APP_IMU_RUNNING,
        .timestamp_us=(uint64_t)GetTickCount64()*1000U,.sample_count=(uint32_t)GetTickCount64(),
        .accel_g={0,0,1}};
    return true;
}

static void public_worker(void)
{
    app_motor_control_handle_t owner=NULL;
    assert(app_motor_control_create(&owner)==APP_MOTOR_CONTROL_OK);
    const app_motor_motion_sensor_t sensor={.read=fake_sensor};
    assert(app_motor_motion_bind_sensor(owner,&sensor)==APP_MOTOR_CONTROL_OK);
    assert(app_motor_motion_bind_sensor(owner,&sensor)==APP_MOTOR_CONTROL_INVALID_STATE);
    app_motion_profile_t p;
    app_motion_profile_default(&p); p.calibrated=true; p.yaw_mix[0]=1000;
    assert(app_motor_motion_configure(owner,&p)==APP_MOTOR_CONTROL_OK);
    Sleep(100);
    assert(app_motor_motion_read(owner,&public_view)==APP_MOTOR_CONTROL_OK);
    assert(public_view.attitude.valid && public_view.profile.calibrated && !public_view.prepared);
    assert(app_motor_motion_prepare(owner,public_view.epoch)==APP_MOTOR_CONTROL_OK);
    Sleep(30);
    assert(app_motor_motion_read(owner,&public_view)==APP_MOTOR_CONTROL_OK && public_view.prepared);
    uint64_t now=(uint64_t)GetTickCount64()*1000U;
    packet=(app_motor_motion_command_t){.epoch=public_view.epoch,.issued_us=now,
        .request={.generation=1,.active=true,.target={.mode=APP_FLIGHT_HEADING,
            .epoch=public_view.attitude.epoch,.sequence=1,.issued_us=now,.expires_us=now+100000,
            .value=10,.limit_permille=300}}};
    assert(app_motor_motion_submit(owner,&packet)==APP_MOTOR_CONTROL_OK);
    Sleep(30);
    assert(app_motor_motion_read(owner,&public_view)==APP_MOTOR_CONTROL_OK &&
        public_view.arbitration.target_valid && public_view.prepared);
    assert(app_motor_control_read_manual(owner,&public_manual)==APP_MOTOR_CONTROL_OK && public_manual.moving);
    const uint32_t old=public_view.epoch;
    assert(app_motor_control_post(owner,APP_MOTOR_CONTROL_ACTION_MANUAL_PREPARE)==APP_MOTOR_CONTROL_OK);
    Sleep(30);
    assert(app_motor_motion_stop(owner,old)==APP_MOTOR_CONTROL_OK);
    Sleep(20);
    assert(app_motor_control_read_manual(owner,&public_manual)==APP_MOTOR_CONTROL_OK &&
        public_manual.enabled && public_manual.source==APP_MOTOR_CONTROL_SOURCE_TOUCH);
    assert(app_motor_control_post(owner,APP_MOTOR_CONTROL_ACTION_DISARM)==APP_MOTOR_CONTROL_OK);
    Sleep(20);
    assert(app_motor_control_destroy(&owner)==APP_MOTOR_CONTROL_OK && owner==NULL);
    puts("motion: public PC worker sensor binding/configure/prepare/output and late stop after takeover passed");
}

static void full_power_profile(void)
{
    reset();
    app_motion_profile_t p=core.motion.view.profile, decoded;
    uint8_t data[APP_MOTION_PROFILE_BYTES];
    p.yaw_mix[0]=-1000; p.yaw_mix[1]=0; p.yaw_mix[2]=0;
    p.minimum[0]=1000; p.limit[0]=1000;
    assert(app_motion_profile_encode(&p,data) && data[2]==APP_MOTION_PROFILE_VERSION);
    assert(app_motion_profile_decode(data,&decoded));
    assert(decoded.minimum[0]==1000 && decoded.limit[0]==1000 && decoded.yaw_mix[0]==-1000);
    p.limit[0]=1001; assert(!app_motion_profile_valid(&p));
    assert(motor_motion_configure(&core,&decoded));
    for (unsigned i=0;i<4;++i) step(20,true);
    prepare(); target(1,10,80000);
    packet.request.target.limit_permille=1000;
    assert(motor_motion_submit(&core,&packet,clock_us));
    step(10,true);
    assert(core.snapshot.motor[0].input_b_permille==1000);
    for (unsigned i=1;i<3;++i)
        assert(!core.snapshot.motor[i].input_a_permille && !core.snapshot.motor[i].input_b_permille);
    target(1,-10,80000); packet.request.target.limit_permille=1000;
    assert(motor_motion_submit(&core,&packet,clock_us)); step(10,true); assert(zero());
    for (unsigned i=0;i<4;++i) { step(10,true); assert(zero()); }
    step(10,true); assert(core.snapshot.motor[0].input_a_permille==1000);
    assert(app_motor_control_core_apply(&core,APP_MOTOR_CONTROL_ACTION_ESTOP)==APP_MOTOR_CONTROL_OK);
    step(10,true); assert(zero());
    puts("motion: full-power v1 profile roundtrip, 10-degree minimum, polarity, reversal and E-STOP passed");
}

static void three_axis_play(void)
{
    reset();
    app_motion_profile_t p=core.motion.view.profile;
    p.yaw_mix[0]=-1000; p.yaw_mix[1]=p.yaw_mix[2]=0;
    p.minimum[1]=p.minimum[2]=300; p.limit[1]=400; p.limit[2]=500;
    assert(motor_motion_configure(&core,&p));
    for (unsigned i=0;i<4;++i) step(20,true);
    prepare(); target(1,0,200000);
    packet.request.lift_permille=350; packet.request.thrust_permille=450;
    assert(motor_motion_submit(&core,&packet,clock_us)); step(10,true);
    assert(!core.snapshot.motor[0].input_a_permille && !core.snapshot.motor[0].input_b_permille);
    assert(core.snapshot.motor[1].input_a_permille==350);
    assert(core.snapshot.motor[2].input_a_permille==450);
    /* Immutable source frame includes translation, even if heading is unchanged. */
    packet.request.thrust_permille=400; packet.issued_us=clock_us;
    assert(motor_motion_submit(&core,&packet,clock_us)); step(10,true);
    assert(zero() && core.motion.view.arbitration.state==APP_MOTION_INVALID);
    target(2,10,200000);
    packet.request.lift_permille=-1000; packet.request.thrust_permille=-1000;
    assert(motor_motion_submit(&core,&packet,clock_us));
    for (unsigned i=0;i<7;++i) step(10,true);
    assert(core.snapshot.motor[0].input_b_permille>0);
    assert(core.snapshot.motor[1].input_b_permille==400);
    assert(core.snapshot.motor[2].input_b_permille==500);
    for (unsigned i=0;i<15;++i) step(10,true);
    assert(zero() && !core.manual.enabled); /* Heartbeat ends all three together. */
    prepare(); target(3,0,80000);
    packet.request.lift_permille=1; packet.request.thrust_permille=1;
    assert(motor_motion_submit(&core,&packet,clock_us)); step(10,true);
    assert(core.snapshot.motor[1].input_a_permille==300 && core.snapshot.motor[2].input_a_permille==300);
    step(70,true); assert(zero()); /* Original deadline is shared by all axes. */
    target(4,0,80000); packet.request.lift_permille=1001;
    assert(motor_motion_submit(&core,&packet,clock_us)); step(10,true);
    assert(zero() && core.motion.view.arbitration.state==APP_MOTION_INVALID);
    target(5,0,80000); packet.request.lift_permille=350; packet.request.thrust_permille=350;
    assert(motor_motion_submit(&core,&packet,clock_us)); step(10,true); assert(!zero());
    packet.pause=true; packet.issued_us=clock_us;
    assert(motor_motion_submit(&core,&packet,clock_us)); step(10,true); assert(zero());
    packet.pause=false; packet.issued_us=clock_us;
    assert(motor_motion_submit(&core,&packet,clock_us)); step(10,true); assert(zero());
    target(6,0,80000); packet.request.lift_permille=350; packet.request.thrust_permille=350;
    assert(motor_motion_submit(&core,&packet,clock_us)); step(10,true); assert(!zero());
    assert(app_motor_control_core_apply(&core,APP_MOTOR_CONTROL_ACTION_ESTOP)==APP_MOTOR_CONTROL_OK);
    step(10,true); assert(zero() && !core.manual.enabled);
    puts("motion: three-axis output, saved caps, breakaway, immutable vectors, expiry, pause/no replay and E-STOP passed");
}

static void play_posture_and_coast(void)
{
    for (unsigned fault=0; fault<7; ++fault) {
        reset(); prepare(); target(1,15,80000); step(10,true);
        assert(!zero());
        const app_flight_snapshot_t stable=core.motion.view.attitude;
        if (fault==0) core.motion.view.attitude.roll_deg=25.1f;
        if (fault==1) core.motion.view.attitude.pitch_deg=-25.1f;
        if (fault>=2 && fault<=4) core.motion.view.attitude.gyro_body_dps[fault-2]=45.1f;
        if (fault==5) core.motion.view.attitude.gyro_body_dps[0]=NAN;
        if (fault==6) core.motion.view.attitude.yaw_rate_dps=-45.1f;
        motor_motion_tick(&core,clock_us);
        assert(app_motor_control_core_tick(&core,(uint32_t)(clock_us/1000))==APP_MOTOR_CONTROL_OK);
        assert(zero() && core.motion.view.prepared);
        assert(core.motion.view.arbitration.state==APP_MOTION_DATA);
        core.motion.view.attitude=stable;
        target(1,15,80000); step(10,true); assert(zero());
        target(2,15,80000); step(10,true); assert(!zero());
        /* Even with a nonzero heading error the coast target cuts yaw output. */
        target(2,15,80000); packet.request.target.limit_permille=0;
        assert(motor_motion_submit(&core,&packet,clock_us)); step(10,true);
        assert(zero() && core.motion.view.prepared && core.motion.view.arbitration.target_valid);
        target(2,-15,80000); step(10,true);
        for (unsigned i=0;i<5;++i) step(10,true);
        assert(!zero()); /* Same live episode can continue after a coast. */
    }
    puts("motion: excessive tilt/all-axis rate abort episode, retain preparation, no replay, zero-yaw coast and restart passed");
}

static void relative_height_correction(void)
{
    reset();
    app_motion_profile_t p=core.motion.view.profile;
    p.yaw_mix[0]=-1000; p.yaw_mix[1]=p.yaw_mix[2]=0;
    p.minimum[1]=300; p.limit[1]=400; p.minimum[2]=300; p.limit[2]=500;
    assert(motor_motion_configure(&core,&p));
    for (unsigned i=0;i<4;++i) step(20,true);
    core.motion.view.environment=(app_motor_environment_t){.altitude_sensor_ready=true,
        .altitude_valid=true,.sampled_us=clock_us,.altitude_cm=0,.vertical_speed_cm_s=0};
    core.motion.view.environment.altitude_valid=false;
    assert(!motor_motion_prepare(&core,core.manual.epoch,clock_us));
    core.motion.view.environment.altitude_valid=true;
    prepare(); target(1,0,200000); step(10,true);
    assert(core.motion.view.height_holding && fabsf(core.motion.view.height_error_cm)<0.01f);
    assert(core.snapshot.motor[1].input_a_permille==0 && core.snapshot.motor[1].input_b_permille==0);
    packet.request.active=false;packet.issued_us=clock_us;
    assert(motor_motion_submit(&core,&packet,clock_us));step(10,true);
    core.motion.view.environment.altitude_cm=-20.0f;
    step(10,true);
    assert(core.snapshot.motor[1].input_a_permille>=300);
    packet.pause=true;packet.issued_us=clock_us;
    assert(motor_motion_submit(&core,&packet,clock_us));step(10,true);assert(zero());
    packet.pause=false;packet.issued_us=clock_us;
    core.motion.view.environment.altitude_cm=0.0f;
    assert(motor_motion_submit(&core,&packet,clock_us));step(10,true);
    target(2,0,200000);
    packet.request.lift_permille=0; packet.request.thrust_permille=0; packet.issued_us=clock_us;
    assert(motor_motion_submit(&core,&packet,clock_us));
    core.motion.view.environment.altitude_cm=20.0f;
    core.motion.view.environment.vertical_speed_cm_s=10.0f;
    for (unsigned i=0;i<6;++i) step(10,true);
    assert(core.snapshot.motor[1].input_b_permille>=300 && core.snapshot.motor[1].input_b_permille<=400);
    core.motion.view.environment.altitude_valid=false;
    step(10,true);
    assert(zero() && !core.manual.enabled && core.motion.view.stop_reason==APP_MOTOR_MOTION_STOP_HEIGHT);
    puts("motion: baseline gate, idle hold, explicit pause, damped M2 correction and stale-height stop passed");
}

static void explicit_height_performance(void)
{
    reset();
    app_motion_profile_t p=core.motion.view.profile;
    p.yaw_mix[0]=-1000;p.yaw_mix[1]=p.yaw_mix[2]=0;
    p.minimum[0]=p.minimum[1]=300;p.limit[0]=1000;p.limit[1]=700;
    assert(motor_motion_configure(&core,&p));step(20,true);
    core.motion.view.environment=(app_motor_environment_t){.altitude_sensor_ready=true,
        .altitude_valid=true,.sampled_us=clock_us};
    prepare();target(1,30,200000);
    packet.request.target.mode=APP_FLIGHT_EXPRESSIVE_HEADING;
    packet.request.target.limit_permille=1000;
    packet.request.height_target_valid=true;packet.request.height_target_cm=25;
    assert(motor_motion_submit(&core,&packet,clock_us));step(10,true);
    assert(core.manual.requested[0]==-1000 && core.manual.requested[1]==700);
    assert(core.motion.view.height_target_cm==25);
    /* Height belongs to the immutable source frame, just like yaw. */
    packet.request.height_target_cm=30;packet.issued_us=clock_us;
    assert(motor_motion_submit(&core,&packet,clock_us));step(10,true);
    assert(zero() && core.motion.view.arbitration.state==APP_MOTION_INVALID);
    core.motion.view.environment.altitude_cm=25;
    target(2,0,200000);packet.request.target.mode=APP_FLIGHT_EXPRESSIVE_HEADING;
    packet.request.height_target_valid=true;packet.request.height_target_cm=25;
    assert(motor_motion_submit(&core,&packet,clock_us));step(10,true);assert(zero());
    core.motion.view.environment.altitude_cm=15;
    packet.request.active=false;packet.issued_us=clock_us;
    assert(motor_motion_submit(&core,&packet,clock_us));step(10,true);
    assert(zero() && core.motion.view.height_target_cm==15);
    target(3,0,200000);packet.request.height_target_valid=true;packet.request.height_target_cm=-10;
    assert(motor_motion_submit(&core,&packet,clock_us));step(10,true);
    assert(core.manual.requested[1]==-700);
    core.motion.view.environment.altitude_valid=false;step(10,true);
    assert(zero() && !core.manual.enabled && core.motion.view.stop_reason==APP_MOTOR_MOTION_STOP_HEIGHT);
    puts("motion: expressive turn/full cap, explicit rise/descent, height mutation, measured settle, withdrawal and stale-height stop passed");
}

static void manual_head_interlock(void)
{
    reset();
    core.motion.view.environment.head_blocked=true;
    assert(!motor_motion_prepare(&core,core.manual.epoch,clock_us));
    assert(app_motor_control_core_apply(&core,APP_MOTOR_CONTROL_ACTION_MANUAL_PREPARE)==APP_MOTOR_CONTROL_INVALID_STATE);
    core.motion.view.environment.head_blocked=false;
    prepare(); target(1,10,80000); step(10,true);
    assert(!zero());
    core.motion.view.environment.head_blocked=true;
    step(10,true);
    assert(zero() && !core.manual.enabled && core.motion.view.stop_reason==APP_MOTOR_MOTION_STOP_HEAD);
    puts("motion: head movement blocks prepare and immediately stops propulsion");
}
static void visual_follow_output(void)
{
    reset();app_motion_profile_t p=core.motion.view.profile;
    p.yaw_mix[1]=0;p.limit[0]=p.limit[1]=p.limit[2]=500;
    assert(motor_motion_configure(&core,&p));step(20,true);prepare();
    packet=(app_motor_motion_command_t){.epoch=core.manual.epoch,.issued_us=clock_us,.follow_mode=true,
        .request={.generation=1,.active=true,.target={.mode=APP_FLIGHT_HEADING,
            .epoch=core.motion.view.attitude.epoch,.sequence=1,.issued_us=clock_us,
            .expires_us=clock_us+200000,.value=core.motion.view.attitude.yaw_deg+15,.limit_permille=400},
            .thrust_permille=350}};
    assert(motor_motion_submit(&core,&packet,clock_us));step(10,true);
    /* Mode transfer and cancellation establish an issuance floor; a new visual
     * observation, not the old generation, is needed after that boundary. */
    packet.issued_us=clock_us;packet.request.generation=2;packet.request.target.sequence=2;
    packet.request.target.issued_us=clock_us;packet.request.target.expires_us=clock_us+180000;
    assert(motor_motion_submit(&core,&packet,clock_us));step(10,true);
    assert(core.motion.view.arbitration.source==APP_MOTION_FOLLOW);
    assert(core.manual.requested[2]==350 && core.manual.requested[0]!=0);
    packet.pause=true;packet.issued_us=clock_us;
    assert(motor_motion_submit(&core,&packet,clock_us));step(10,true);assert(zero());
    puts("motion: follow M1 heading plus bounded M3 thrust uses existing arbitration, caps and pause stop");
}

int main(void)
{
    profile_contract(); prepare_contract(); drive_and_expiry(); missing_ui_and_sensor();
    takeover(); emergency_and_pause(); reversal_and_tilt(); full_power_profile();
    three_axis_play(); play_posture_and_coast(); relative_height_correction(); explicit_height_performance(); manual_head_interlock();visual_follow_output();
    app_motor_control_core_deinit(&core);
    public_worker();
    puts("motion foundation: 15 integrated test groups passed (real estimator/arbiter/safety/PC worker + simulated HAL)");
    return 0;
}
