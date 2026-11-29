// SPDX-License-Identifier: Apache-2.0
#include "app_flight.h"
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void emit(app_flight_handle_t f,uint64_t now_us,unsigned index)
{
    app_flight_snapshot_t s;app_flight_preview_t p;
    if (!app_flight_read(f,now_us,&s) || !app_flight_preview(f,now_us,&p)) exit(2);
    printf("%u,%" PRIu64 ",%u,%u,%" PRIu32 ",%u,%.5f,%.5f,%.5f,%.5f,%.6f,%" PRIu64 ",%u,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f\n",
        index,now_us,(unsigned)s.state,(unsigned)s.valid,s.epoch,(unsigned)s.gravity_used,
        (double)s.roll_deg,(double)s.pitch_deg,(double)s.yaw_deg,(double)s.yaw_rate_dps,
        (double)s.dt_s,s.updates,(unsigned)p.state,(double)p.yaw_permille,(double)p.desired_rate_dps,
        (double)s.accel_body_g[0],(double)s.accel_body_g[1],(double)s.accel_body_g[2],
        (double)s.gyro_body_dps[0],(double)s.gyro_body_dps[1],(double)s.gyro_body_dps[2]);
}

int main(int argc,char **argv)
{
    app_flight_config_t config;app_flight_default_config(&config);app_flight_handle_t f=NULL;
    if (!app_flight_create(&config,&f)) return 2;
    puts("index,timestamp_us,state,valid,epoch,gravity,roll,pitch,yaw,yaw_rate,dt_s,updates,preview_state,correction,desired_rate,ax,ay,az,gx,gy,gz");
    if (argc>1 && (strcmp(argv[1],"--replay")==0 || strcmp(argv[1],"--map")==0)) {
        app_imu_snapshot_t input={0};unsigned valid,state,index=0;
        while(scanf("%" SCNu64 " %f %f %f %f %f %f %u %u",
                    &input.timestamp_us,&input.accel_g[0],&input.accel_g[1],&input.accel_g[2],
                    &input.gyro_dps[0],&input.gyro_dps[1],&input.gyro_dps[2],&valid,&state)==9) {
            input.valid=valid!=0;input.state=(app_imu_state_t)state;
            if(strcmp(argv[1],"--map")==0) {
                app_flight_destroy(&f);
                if(!app_flight_create(&config,&f))return 2;
            }
            (void)app_flight_update(f,&input,input.timestamp_us);emit(f,input.timestamp_us,index++);
        }
    } else {
        const char *scenario=argc>1?argv[1]:"right";
        uint64_t sequence=0;
        for(unsigned i=0;i<=250;++i) {
            const uint64_t now=1000000U+(uint64_t)i*20000U;
            const float t=(float)i*0.02f;
            float rate=t>=1 && t<3 ? 25*sinf((t-1)*1.57079632679f):0;
            if(strcmp(scenario,"left")==0)rate=-rate;
            if(strcmp(scenario,"heading")==0)rate=t>=1 && t<3?15:0;
            app_imu_snapshot_t input={.state=APP_IMU_RUNNING,.valid=true,.timestamp_us=now,
                .accel_g={0,0,1},.gyro_dps={0,0,-rate}};
            const bool missing=strcmp(scenario,"stale")==0 && i>=100 && i<120;
            if(!missing)(void)app_flight_update(f,&input,now);
            app_flight_snapshot_t s;(void)app_flight_read(f,now,&s);
            const bool expiry=strcmp(scenario,"expiry")==0;
            const bool stopped=strcmp(scenario,"stop")==0;
            const bool issue=i>=50 && i<200 && i%5==0 &&
                (!expiry || i==50) && (!stopped || i<100);
            if(issue && s.valid) {
                const app_flight_target_t target={
                    .mode=strcmp(scenario,"heading")==0?APP_FLIGHT_HEADING:APP_FLIGHT_RATE,
                    .epoch=s.epoch,.sequence=++sequence,.issued_us=now,.expires_us=now+200000,
                    .value=strcmp(scenario,"heading")==0?35:0,.limit_permille=200,
                };
                if(!app_flight_set_target(f,&target,now))return 3;
            }
            if(stopped && i==100)app_flight_cancel_target(f,now);
            emit(f,now,i);
        }
    }
    app_flight_destroy(&f);return 0;
}
