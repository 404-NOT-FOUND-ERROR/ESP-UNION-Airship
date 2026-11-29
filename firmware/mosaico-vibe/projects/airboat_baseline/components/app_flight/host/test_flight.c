// SPDX-License-Identifier: Apache-2.0
#include "app_flight.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#define RAD 0.01745329251994329577f
static unsigned groups;
static void passed(const char *name) { ++groups; printf("PASS %02u %s\n",groups,name); }
static void near(float a,float b,float tolerance)
{
    if (!isfinite(a) || fabsf(a-b)>tolerance)
        fprintf(stderr,"group=%u actual=%f expected=%f tolerance=%f\n",groups+1,(double)a,(double)b,(double)tolerance);
    assert(isfinite(a)); assert(fabsf(a-b)<=tolerance);
}
static app_flight_handle_t create(void)
{
    app_flight_config_t config; app_flight_default_config(&config);
    app_flight_handle_t f=NULL; assert(app_flight_create(&config,&f)); return f;
}
/* Test inputs are built independently in FRD, then converted to sensor axes. */
static app_imu_snapshot_t sample(uint64_t t,float roll,float pitch,float gx,float gy,float gz)
{
    const float r=roll*RAD,p=pitch*RAD;
    const float a[3]={sinf(p),-sinf(r)*cosf(p),-cosf(r)*cosf(p)};
    return (app_imu_snapshot_t){.state=APP_IMU_RUNNING,.valid=true,.sample_count=UINT32_MAX,
        .timestamp_us=t,.accel_g={-a[1],-a[0],-a[2]},.gyro_dps={-gy,-gx,-gz}};
}
static app_flight_snapshot_t read_at(app_flight_handle_t f,uint64_t t)
{
    app_flight_snapshot_t s; assert(app_flight_read(f,t,&s)); return s;
}
static void put(app_flight_handle_t f,app_imu_snapshot_t *s)
{
    assert(app_flight_update(f,s,s->timestamp_us)==APP_FLIGHT_ACCEPTED);
}
static app_flight_target_t target(app_flight_snapshot_t s,uint64_t seq,app_flight_mode_t mode,float v)
{
    return (app_flight_target_t){.mode=mode,.epoch=s.epoch,.sequence=seq,
        .issued_us=s.timestamp_us,.expires_us=s.timestamp_us+200000,.value=v,.limit_permille=200};
}
static void config_contract(void)
{
    app_flight_config_t c; app_flight_default_config(&c);app_flight_handle_t f=NULL;
    assert(!app_flight_create(NULL,&f));assert(!app_flight_create(&c,NULL));
    c.sensor_to_body[2][2]=1;assert(!app_flight_create(&c,&f)); // Reflection.
    app_flight_default_config(&c);c.sensor_to_body[0][0]=0.1f;assert(!app_flight_create(&c,&f));
    app_flight_default_config(&c);c.beta=NAN;assert(!app_flight_create(&c,&f));
    app_flight_default_config(&c);c.max_gap_us=100001;assert(!app_flight_create(&c,&f));
    app_flight_default_config(&c);c.max_rate_dps=INFINITY;assert(!app_flight_create(&c,&f));
    app_flight_default_config(&c);c.sensor_to_body[0][0]=NAN;assert(!app_flight_create(&c,&f));
    app_flight_default_config(&c);c.gyro_bias_dps[1]=51;assert(!app_flight_create(&c,&f));
    app_flight_destroy(&f);app_flight_destroy(NULL);passed("config rejects reflection, non-rotation, nonfinite and out-of-contract limits");
}
static void static_poses(void)
{
    const float poses[][2]={{0,0},{30,0},{-30,0},{0,45},{0,-45},{30,40},{-25,-35},{0,89},{180,0}};
    for(unsigned j=0;j<sizeof(poses)/sizeof(poses[0]);++j) {
        app_flight_handle_t f=create(); app_imu_snapshot_t a=sample(1000000,poses[j][0],poses[j][1],0,0,0);
        put(f,&a);
        for(unsigned i=0;i<100;++i) { a.timestamp_us+=20000;put(f,&a); }
        app_flight_snapshot_t s=read_at(f,a.timestamp_us);
        assert(s.valid&&s.gravity_used);near(remainderf(s.roll_deg-poses[j][0],360),0,0.25f);near(s.pitch_deg,poses[j][1],0.25f);
        near(s.yaw_deg,0,0.25f);
        if(j==7) assert(!s.heading_valid);
        app_flight_destroy(&f);
    }
    passed("nine analytical gravity poses: FRD signs, equilibrium, singular heading");
}
static void yaw_truth(float rate)
{
    app_flight_handle_t f=create();app_imu_snapshot_t a=sample(1000000,0,0,0,0,rate);put(f,&a);
    float seconds=0;
    for(unsigned i=0;i<400;++i) {
        const unsigned us=(i%3==0?12000:(i%3==1?28000:20000));seconds+=(float)us/1000000;
        a.timestamp_us+=us;put(f,&a);
        app_flight_snapshot_t s=read_at(f,a.timestamp_us);
        float angle=fmodf(rate*seconds+180,360);if(angle<0)angle+=360;angle-=180;
        near(remainderf(s.yaw_deg-angle,360),0,0.03f);near(s.yaw_rate_dps,rate,0.001f);
    }
    app_flight_destroy(&f);
}
static void compound_rotation(void)
{
    app_flight_config_t c;app_flight_default_config(&c);c.beta=0;
    app_flight_handle_t f=NULL;assert(app_flight_create(&c,&f));
    const float rates[3]={12,-17,23},speed=sqrtf(12*12+17*17+23*23);
    app_imu_snapshot_t a=sample(1000000,0,0,12,-17,23);put(f,&a);
    for(unsigned i=1;i<=200;++i) {
        const float half=speed*RAD*(float)i*0.02f*0.5f;
        const float q[4]={cosf(half),rates[0]/speed*sinf(half),rates[1]/speed*sinf(half),rates[2]/speed*sinf(half)};
        const float ab[3]={-2*(q[1]*q[3]-q[0]*q[2]),-2*(q[2]*q[3]+q[0]*q[1]),-(1-2*(q[1]*q[1]+q[2]*q[2]))};
        a.timestamp_us+=20000;a.accel_g[0]=-ab[1];a.accel_g[1]=-ab[0];a.accel_g[2]=-ab[2];put(f,&a);
        const app_flight_snapshot_t s=read_at(f,a.timestamp_us);
        float dot=0,norm=0;for(unsigned k=0;k<4;++k){dot+=q[k]*s.quaternion[k];norm+=s.quaternion[k]*s.quaternion[k];}
        assert(fabsf(dot)>0.99999f);near(norm,1,1e-5f);
    }
    app_flight_destroy(&f);passed("compound constant-axis rotation matches analytical exponential quaternion");
}
static void gravity_correction(void)
{
    app_flight_handle_t f=create();app_imu_snapshot_t a=sample(1000000,0,0,0,0,0);put(f,&a);
    // No gyro motion: gravity feedback alone should converge toward the changed tilt.
    for(unsigned i=0;i<600;++i) {a=sample(a.timestamp_us+20000,30,-20,0,0,0);put(f,&a);}
    app_flight_snapshot_t s=read_at(f,a.timestamp_us);
    near(s.roll_deg,30,0.3f);near(s.pitch_deg,-20,0.3f);
    app_flight_destroy(&f);passed("gravity feedback converges independently from gyro integration");
}
static void gyro_only_and_bias(void)
{
    app_flight_handle_t f=create();app_imu_snapshot_t a=sample(1000000,0,0,0,0,30);put(f,&a);
    for(unsigned i=0;i<100;++i){a.timestamp_us+=20000;a.accel_g[2]=(i%2)?2:0;put(f,&a);}
    app_flight_snapshot_t s=read_at(f,a.timestamp_us);assert(s.valid&&!s.gravity_used);near(s.yaw_deg,60,0.01f);
    app_flight_destroy(&f);passed("zero-g and dynamic acceleration retain gyro-only attitude");
    f=create();a=sample(1000000,0,0,0,0,30);a.accel_g[2]=0;
    assert(app_flight_update(f,&a,a.timestamp_us)==APP_FLIGHT_REJECTED);
    s=read_at(f,a.timestamp_us);assert(!s.valid&&s.epoch==0);
    a=sample(1020000,0,0,0,0,0);put(f,&a);s=read_at(f,a.timestamp_us);near(s.yaw_deg,0,1e-6f);
    app_flight_destroy(&f);passed("first anchor requires trusted gravity");
    app_flight_config_t c;app_flight_default_config(&c);c.gyro_bias_dps[2]=-5;
    assert(app_flight_create(&c,&f));a=sample(1000000,0,0,0,0,5);put(f,&a);
    for(unsigned i=0;i<100;++i){a.timestamp_us+=20000;put(f,&a);}
    s=read_at(f,a.timestamp_us);near(s.yaw_deg,0,1e-5f);app_flight_destroy(&f);
    passed("configured sensor-frame bias removed before proper body rotation");
}
static void timing(void)
{
    app_flight_handle_t f=create();app_imu_snapshot_t a=sample(1000000,0,0,0,0,50);put(f,&a);
    for(unsigned i=0;i<5;++i)assert(app_flight_update(f,&a,a.timestamp_us+i*1000)==APP_FLIGHT_DUPLICATE);
    app_flight_snapshot_t s=read_at(f,1004000);assert(s.updates==1);near(s.yaw_deg,0,0.001f);
    a.timestamp_us=1020000;put(f,&a);s=read_at(f,a.timestamp_us);assert(s.updates==2);near(s.yaw_deg,1,0.001f);
    app_flight_destroy(&f);passed("timestamp dedup integrates once despite saturated sample_count");
    f=create();a=sample(1000000,0,0,0,0,30);put(f,&a);
    s=read_at(f,1100000);assert(s.valid);s=read_at(f,1100001);assert(!s.valid&&s.state==APP_FLIGHT_STALE);
    a.timestamp_us=1120000;assert(app_flight_update(f,&a,a.timestamp_us)==APP_FLIGHT_REJECTED);
    s=read_at(f,a.timestamp_us);assert(s.state==APP_FLIGHT_GAP);
    a.timestamp_us+=20000;put(f,&a);s=read_at(f,a.timestamp_us);assert(s.epoch==2);near(s.yaw_deg,0,0.001f);
    app_flight_destroy(&f);passed("stale boundary, long gap rejection and next trusted reanchor");
    f=create();a=sample(1000000,0,0,0,0,0);put(f,&a);
    a.timestamp_us=1020000;assert(app_flight_update(f,&a,1010000)==APP_FLIGHT_REJECTED);
    a.timestamp_us=999999;assert(app_flight_update(f,&a,1020000)==APP_FLIGHT_REJECTED);
    a.timestamp_us=1040000;put(f,&a);s=read_at(f,a.timestamp_us);assert(s.epoch==2);
    s=read_at(f,1039999);assert(!s.valid&&s.state==APP_FLIGHT_TIME_ORDER);
    a.timestamp_us=1060000;put(f,&a);s=read_at(f,a.timestamp_us);assert(s.epoch==3);
    app_flight_destroy(&f);passed("future sample, reordered sample and backward caller clock invalidate continuity");
}
static void malformed(void)
{
    for(unsigned i=0;i<7;++i) {
        app_flight_handle_t f=create();app_imu_snapshot_t a=sample(1000000,0,0,0,0,0);put(f,&a);
        a.timestamp_us+=20000;
        if(i==0)a.accel_g[0]=NAN;if(i==1)a.gyro_dps[2]=INFINITY;
        if(i==2)a.accel_g[2]=4.01f;if(i==3)a.gyro_dps[0]=501;
        if(i==4)a.valid=false;if(i==5)a.state=APP_IMU_DEGRADED;if(i==6)a.timestamp_us=0;
        assert(app_flight_update(f,&a,1020000)==APP_FLIGHT_REJECTED);
        app_flight_snapshot_t s=read_at(f,1020000);assert(!s.valid);for(unsigned j=0;j<4;++j)assert(isfinite(s.quaternion[j]));
        app_flight_destroy(&f);
    }
    passed("nonfinite, saturation, read-error and invalid timestamp reject without NaN propagation");
}
static void previews(void)
{
    app_flight_handle_t f=create();app_imu_snapshot_t a=sample(1000000,0,0,0,0,30);put(f,&a);
    app_flight_snapshot_t s=read_at(f,a.timestamp_us);app_flight_target_t t=target(s,1,APP_FLIGHT_RATE,0);
    assert(app_flight_set_target(f,&t,a.timestamp_us));app_flight_preview_t p;
    assert(app_flight_preview(f,a.timestamp_us,&p));near(p.yaw_permille,-120,0.001f);
    app_flight_destroy(&f);passed("positive right rotation produces negative damping correction");
    f=create();a=sample(1000000,0,0,0,0,0);put(f,&a);s=read_at(f,a.timestamp_us);
    t=target(s,1,APP_FLIGHT_HEADING,90);t.limit_permille=50;assert(app_flight_set_target(f,&t,a.timestamp_us));
    assert(app_flight_preview(f,a.timestamp_us,&p));near(p.desired_rate_dps,45,0.001f);near(p.yaw_permille,50,0.001f);
    app_flight_destroy(&f);passed("heading-to-rate and output limits apply independently");
    f=create();a=sample(1000000,0,0,0,0,100);put(f,&a);
    for(unsigned i=0;i<90;++i){a.timestamp_us+=20000;put(f,&a);}s=read_at(f,a.timestamp_us);
    assert(fabsf(s.yaw_deg)>179.9f);t=target(s,1,APP_FLIGHT_HEADING,-170);assert(app_flight_set_target(f,&t,a.timestamp_us));
    assert(app_flight_preview(f,a.timestamp_us,&p));near(p.heading_error_deg,10,0.03f);
    app_flight_destroy(&f);passed("heading error takes short path across +/-180 degrees");
    f=create();a=sample(1000000,0,0,0,0,0);put(f,&a);s=read_at(f,a.timestamp_us);
    t=target(s,1,APP_FLIGHT_RATE,20);assert(app_flight_set_target(f,&t,a.timestamp_us));
    for(unsigned i=0;i<10;++i){a.timestamp_us+=20000;put(f,&a);}
    assert(app_flight_preview(f,a.timestamp_us,&p));assert(p.state==APP_FLIGHT_PREVIEW_EXPIRED);near(p.yaw_permille,0,0);
    a.timestamp_us+=20000;put(f,&a);assert(app_flight_preview(f,a.timestamp_us,&p));near(p.yaw_permille,0,0);
    app_flight_destroy(&f);passed("sensor updates never extend target lease; expiry is exact and persistent");
    f=create();a=sample(1000000,0,0,0,0,0);put(f,&a);s=read_at(f,a.timestamp_us);
    t=target(s,1,APP_FLIGHT_RATE,20);assert(app_flight_set_target(f,&t,a.timestamp_us));
    app_flight_cancel_target(f,a.timestamp_us+10000);a.timestamp_us+=20000;put(f,&a);
    assert(app_flight_preview(f,a.timestamp_us,&p));assert(p.state==APP_FLIGHT_PREVIEW_STOPPED);near(p.yaw_permille,0,0);
    t.sequence=2;assert(!app_flight_set_target(f,&t,a.timestamp_us)); // Issued before stop.
    t=target(read_at(f,a.timestamp_us),2,APP_FLIGHT_RATE,20);assert(app_flight_set_target(f,&t,a.timestamp_us));
    assert(!app_flight_set_target(f,&t,a.timestamp_us)); // Replayed sequence clears preview.
    assert(app_flight_preview(f,a.timestamp_us,&p));near(p.yaw_permille,0,0);app_flight_destroy(&f);
    passed("cancel clears target, blocks pre-stop issuance and replayed sequence");
    f=create();a=sample(1000000,70,0,0,0,0);put(f,&a);s=read_at(f,a.timestamp_us);
    t=target(s,1,APP_FLIGHT_RATE,20);assert(app_flight_set_target(f,&t,a.timestamp_us));
    assert(app_flight_preview(f,a.timestamp_us,&p));assert(p.state==APP_FLIGHT_PREVIEW_TILT);near(p.yaw_permille,0,0);
    app_flight_destroy(&f);passed("excessive tilt clears target and suppresses preview");
    f=create();a=sample(1000000,0,0,0,0,0);put(f,&a);s=read_at(f,a.timestamp_us);
    t=target(s,1,APP_FLIGHT_RATE,20);assert(app_flight_set_target(f,&t,a.timestamp_us));
    a.valid=false;a.timestamp_us+=20000;assert(app_flight_update(f,&a,a.timestamp_us)==APP_FLIGHT_REJECTED);
    assert(app_flight_preview(f,a.timestamp_us,&p));near(p.yaw_permille,0,0);
    a.valid=true;a.timestamp_us+=20000;put(f,&a);t.sequence=2;assert(!app_flight_set_target(f,&t,a.timestamp_us));
    app_flight_destroy(&f);passed("invalid feedback clears target; reanchored epoch rejects old heading reference");
    for(unsigned i=0;i<8;++i) {
        f=create();a=sample(1000000,0,0,0,0,0);put(f,&a);s=read_at(f,a.timestamp_us);t=target(s,1,APP_FLIGHT_RATE,20);
        if(i==0)t.expires_us=t.issued_us+250001;if(i==1)t.issued_us+=1;if(i==2)t.expires_us=t.issued_us;
        if(i==3)t.value=NAN;if(i==4)t.mode=(app_flight_mode_t)9;if(i==5)t.value=46;
        if(i==6)t.limit_permille=301;if(i==7)t.epoch++;
        assert(!app_flight_set_target(f,&t,a.timestamp_us));assert(app_flight_preview(f,a.timestamp_us,&p));near(p.yaw_permille,0,0);
        app_flight_destroy(&f);
    }
    passed("malformed, future, expired, wrong epoch and out-of-range targets rejected");
}
static void full_output_range(void)
{
    app_flight_config_t c; app_flight_default_config(&c);
    c.max_output_permille=1001;
    app_flight_handle_t f=NULL; assert(!app_flight_create(&c,&f));
    c.max_output_permille=1000; c.rate_gain=100;
    assert(app_flight_create(&c,&f));
    app_imu_snapshot_t a=sample(1000000,0,0,0,0,0); put(f,&a);
    app_flight_snapshot_t s=read_at(f,a.timestamp_us);
    app_flight_target_t t=target(s,1,APP_FLIGHT_RATE,45); t.limit_permille=1000;
    assert(app_flight_set_target(f,&t,a.timestamp_us));
    app_flight_preview_t p; assert(app_flight_preview(f,a.timestamp_us,&p));
    near(p.yaw_permille,1000,0);
    t.sequence=2; t.value=-45; t.limit_permille=400;
    assert(app_flight_set_target(f,&t,a.timestamp_us));
    assert(app_flight_preview(f,a.timestamp_us,&p)); near(p.yaw_permille,-400,0);
    app_flight_destroy(&f);
    passed("full-scale correction and lower per-request cap; config above 1000 rejected");
}

/* Build a measured sensor sample from desired motion around the tilted
 * accepted installation, without using production neutral-transform code. */
static app_imu_snapshot_t trimmed_sample(uint64_t t,float rr,float pp,float rate,float head)
{
    const float r0=3*RAD,p0=-40*RAD,r=rr*RAD,p=pp*RAD;
    const float balanced[2][3]={{sinf(p),-sinf(r)*cosf(p),-cosf(r)*cosf(p)},{0,0,rate}};
    float original[2][3];
    for(unsigned v=0;v<2;++v) {
        /* Inverse fixed trim: Rx(-r0) Ry(-p0). */
        const float x=cosf(p0)*balanced[v][0]-sinf(p0)*balanced[v][2];
        const float z=sinf(p0)*balanced[v][0]+cosf(p0)*balanced[v][2];
        const float y=balanced[v][1];
        const float oy=cosf(r0)*y+sinf(r0)*z,oz=-sinf(r0)*y+cosf(r0)*z;
        original[v][0]=cosf(head*RAD)*x-sinf(head*RAD)*oz;
        original[v][1]=oy;
        original[v][2]=sinf(head*RAD)*x+cosf(head*RAD)*oz;
    }
    return (app_imu_snapshot_t){.valid=true,.state=APP_IMU_RUNNING,.timestamp_us=t,
        .accel_g={-original[0][1],-original[0][0],-original[0][2]},
        .gyro_dps={-original[1][1],-original[1][0],-original[1][2]}};
}
static void accepted_neutral(void)
{
    app_flight_config_t cfg;app_flight_default_config(&cfg);
    cfg.neutral_roll_deg=3;cfg.neutral_pitch_deg=-40;
    app_flight_handle_t f=NULL;assert(app_flight_create(&cfg,&f));
    app_imu_snapshot_t a=trimmed_sample(1000000,0,0,30,0);put(f,&a);
    app_flight_snapshot_t b=read_at(f,a.timestamp_us);
    near(b.roll_deg,0,.01f);near(b.pitch_deg,0,.01f);near(b.yaw_rate_dps,30,.01f);
    for(unsigned i=0;i<100;++i){a=trimmed_sample(1020000+i*20000U,0,0,30,0);put(f,&a);}
    b=read_at(f,a.timestamp_us);near(b.yaw_deg,60,.05f);near(b.pitch_deg,0,.01f);
    app_flight_destroy(&f);passed("accepted tilted mount defines neutral and correct physical yaw axis");
    assert(app_flight_create(&cfg,&f));assert(app_flight_set_head_pitch(f,10));
    a=trimmed_sample(1000000,0,0,0,10);put(f,&a);b=read_at(f,a.timestamp_us);
    near(b.roll_deg,0,.01f);near(b.pitch_deg,0,.01f);
    app_flight_destroy(&f);passed("head-joint compensation precedes fixed neutral rotation");
    assert(app_flight_create(&cfg,&f));a=trimmed_sample(1000000,0,65,0,0);put(f,&a);
    b=read_at(f,a.timestamp_us);near(b.pitch_deg,65,.01f);
    app_flight_target_t t=target(b,1,APP_FLIGHT_RATE,20);assert(app_flight_set_target(f,&t,a.timestamp_us));
    app_flight_preview_t preview;assert(app_flight_preview(f,a.timestamp_us,&preview));
    assert(preview.state==APP_FLIGHT_PREVIEW_TILT);
    app_flight_destroy(&f);passed("60-degree hard limit remains relative to accepted installation");
    cfg.neutral_pitch_deg=NAN;assert(!app_flight_create(&cfg,&f));
    cfg.neutral_pitch_deg=-40;cfg.neutral_roll_deg=91;assert(!app_flight_create(&cfg,&f));
    passed("neutral angles reject invalid or out-of-range calibration");
}
static void expressive_heading(void)
{
    app_flight_config_t cfg;app_flight_default_config(&cfg);cfg.max_output_permille=1000;
    app_flight_handle_t f=NULL;assert(app_flight_create(&cfg,&f));
    app_imu_snapshot_t a=sample(1000000,0,0,0,0,0);put(f,&a);
    app_flight_snapshot_t s=read_at(f,a.timestamp_us);
    app_flight_target_t t=target(s,1,APP_FLIGHT_EXPRESSIVE_HEADING,30);t.limit_permille=1000;
    assert(app_flight_set_target(f,&t,a.timestamp_us));app_flight_preview_t p;
    assert(app_flight_preview(f,a.timestamp_us,&p));near(p.yaw_permille,1000,.01f);
    t.sequence=2;t.limit_permille=600;assert(app_flight_set_target(f,&t,a.timestamp_us));
    assert(app_flight_preview(f,a.timestamp_us,&p));near(p.yaw_permille,600,.01f);
    t.sequence=3;t.value=2;assert(app_flight_set_target(f,&t,a.timestamp_us));
    assert(app_flight_preview(f,a.timestamp_us,&p));near(p.yaw_permille,0,.01f);
    a=sample(1020000,0,0,0,0,10);put(f,&a);s=read_at(f,a.timestamp_us);
    t=target(s,4,APP_FLIGHT_EXPRESSIVE_HEADING,2);t.limit_permille=1000;
    assert(app_flight_set_target(f,&t,a.timestamp_us));assert(app_flight_preview(f,a.timestamp_us,&p));
    assert(p.yaw_permille<0); /* Still rotating near target: active brake. */
    app_flight_destroy(&f);passed("expressive heading reaches full requested cap, reduces near goal and brakes measured rotation");
}
int main(void)
{
    app_flight_handle_t head=create();
    assert(app_flight_set_head_pitch(head,10));
    app_imu_snapshot_t tilted=sample(1000000,0,10,0,0,0);put(head,&tilted);
    app_flight_snapshot_t body=read_at(head,tilted.timestamp_us);
    near(body.pitch_deg,0,.01f);near(body.roll_deg,0,.01f);
    const uint32_t epoch=body.epoch;
    assert(!app_flight_set_head_pitch(head,16));
    assert(app_flight_set_head_pitch(head,0));
    tilted=sample(1020000,0,0,0,0,0);put(head,&tilted);body=read_at(head,tilted.timestamp_us);
    assert(body.epoch>epoch);near(body.pitch_deg,0,.01f);app_flight_destroy(&head);
    passed("settled 10-degree pitch joint is compensated and reanchors without relaxing attitude deadlines");
    accepted_neutral();config_contract();static_poses();yaw_truth(30);passed("right yaw, variable real dt and wrap match analytical truth");
    yaw_truth(-30);passed("left yaw, variable real dt and wrap match analytical truth");
    compound_rotation();gravity_correction();gyro_only_and_bias();timing();malformed();previews();full_output_range();expressive_heading();
    printf("{\"status\":\"passed\",\"groups\":%u}\n",groups);return 0;
}
