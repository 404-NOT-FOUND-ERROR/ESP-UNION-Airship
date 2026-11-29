// SPDX-License-Identifier: Apache-2.0
#include "flight_internal.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

void app_flight_default_config(app_flight_config_t *c)
{
    if (!c) return;
    *c=(app_flight_config_t){
        .sensor_to_body={{0,-1,0},{-1,0,0},{0,0,-1}},
        .beta=0.08f, .gravity_min_g=0.85f, .gravity_max_g=1.15f,
        .stale_us=APP_IMU_STALE_MS*1000U, .max_gap_us=APP_IMU_STALE_MS*1000U,
        .heading_gain=1.5f, .rate_gain=4.0f, .max_rate_dps=45.0f,
        .max_output_permille=300.0f, .max_tilt_deg=60.0f,
    };
}

bool app_flight_create(const app_flight_config_t *c, app_flight_handle_t *out)
{
    if (!out) return false;
    *out=NULL;
    if (!flight_config_valid(c)) return false;
    struct app_flight *f=calloc(1,sizeof(*f));
    if (!f) return false;
    f->config=*c;
    const float r=c->neutral_roll_deg*FLIGHT_DEG_RAD,p=c->neutral_pitch_deg*FLIGHT_DEG_RAD;
    const float cr=cosf(r),sr=sinf(r),cp=cosf(p),sp=sinf(p);
    /* Ry(pitch) Rx(roll) maps the accepted gravity vector to balanced down.
     * Apply to both force and angular velocity, not only displayed angles. */
    const float neutral[3][3]={{cp,sp*sr,sp*cr},{0,cr,-sr},{-sp,cp*sr,cp*cr}};
    memcpy(f->neutral_rotation,neutral,sizeof(neutral));
    f->snapshot.quaternion[0]=1.0f;
    *out=f;
    return true;
}

void app_flight_destroy(app_flight_handle_t *handle)
{
    if (handle) { free(*handle); *handle=NULL; }
}

void flight_invalidate(struct app_flight *f, app_flight_state_t state)
{
    f->snapshot.state=state;
    f->snapshot.valid=false;
    f->snapshot.gravity_used=false;
    f->snapshot.heading_valid=false;
    f->continuous=false;
    f->target_active=false;
    f->target_floor_us=f->last_now_us;
    f->preview_state=APP_FLIGHT_PREVIEW_DATA;
}

bool flight_refresh(struct app_flight *f, uint64_t now_us)
{
    if (now_us < f->last_now_us) {
        flight_invalidate(f,APP_FLIGHT_TIME_ORDER);
        return false;
    }
    f->last_now_us=now_us;
    app_flight_snapshot_t *s=&f->snapshot;
    const uint64_t age=now_us >= s->timestamp_us ? now_us-s->timestamp_us : UINT64_MAX;
    s->age_us=age > UINT32_MAX ? UINT32_MAX : (uint32_t)age;
    if (s->valid && age > f->config.stale_us) flight_invalidate(f,APP_FLIGHT_STALE);
    if (f->target_active && now_us >= f->target.expires_us) {
        f->target_active=false;
        f->preview_state=APP_FLIGHT_PREVIEW_EXPIRED;
    }
    return true;
}

bool app_flight_set_head_pitch(app_flight_handle_t f,float degrees)
{
    if(!f || !isfinite(degrees) || fabsf(degrees)>15)return false;
    if(fabsf(degrees-f->head_pitch_deg)<.001f)return true;
    f->head_pitch_deg=degrees;flight_invalidate(f,APP_FLIGHT_WAITING);return true;
}

static bool input_valid(const app_imu_snapshot_t *s)
{
    if (!s || !s->valid || s->state != APP_IMU_RUNNING || !s->timestamp_us) return false;
    for (unsigned i=0;i<3;++i) {
        if (!isfinite(s->accel_g[i]) || !isfinite(s->gyro_dps[i]) ||
            fabsf(s->accel_g[i]) > APP_IMU_ACCEL_RANGE_G ||
            fabsf(s->gyro_dps[i]) > APP_IMU_GYRO_RANGE_DPS) return false;
    }
    return true;
}

app_flight_update_t app_flight_update(app_flight_handle_t f,
                                     const app_imu_snapshot_t *input, uint64_t now_us)
{
    if (!f) return APP_FLIGHT_REJECTED;
    if (!flight_refresh(f,now_us)) return APP_FLIGHT_REJECTED;
    if (!input_valid(input)) {
        flight_invalidate(f,APP_FLIGHT_INVALID);
        return APP_FLIGHT_REJECTED;
    }
    if (input->timestamp_us > now_us) {
        flight_invalidate(f,APP_FLIGHT_TIME_ORDER);
        return APP_FLIGHT_REJECTED;
    }
    if (now_us-input->timestamp_us > f->config.stale_us) {
        flight_invalidate(f,APP_FLIGHT_STALE);
        return APP_FLIGHT_REJECTED;
    }
    if (input->timestamp_us < f->watermark_us) {
        flight_invalidate(f,APP_FLIGHT_TIME_ORDER);
        return APP_FLIGHT_REJECTED;
    }
    if (input->timestamp_us == f->watermark_us) return APP_FLIGHT_DUPLICATE;
    const uint64_t elapsed=input->timestamp_us-f->watermark_us;
    const bool gap=f->watermark_us && elapsed > f->config.max_gap_us;
    f->watermark_us=input->timestamp_us;
    if (gap) {
        flight_invalidate(f,APP_FLIGHT_GAP);
        return APP_FLIGHT_REJECTED;
    }
    app_flight_snapshot_t *s=&f->snapshot;
    flight_map(&f->config,input,s->accel_body_g,s->gyro_body_dps);
    if(f->head_pitch_deg!=0) {
        const float a=f->head_pitch_deg*FLIGHT_DEG_RAD,c=cosf(a),t=sinf(a);
        float *vectors[]={s->accel_body_g,s->gyro_body_dps};
        for(unsigned i=0;i<2;++i) {
            const float x=vectors[i][0],z=vectors[i][2];
            vectors[i][0]=c*x+t*z;vectors[i][2]=-t*x+c*z;
        }
    }
    if(f->config.neutral_roll_deg!=0 || f->config.neutral_pitch_deg!=0) {
        float *vectors[]={s->accel_body_g,s->gyro_body_dps};
        for(unsigned v=0;v<2;++v) {
            const float original[3]={vectors[v][0],vectors[v][1],vectors[v][2]};
            for(unsigned i=0;i<3;++i) {
                vectors[v][i]=0;
                for(unsigned j=0;j<3;++j)vectors[v][i]+=f->neutral_rotation[i][j]*original[j];
            }
        }
    }
    const float norm=hypotf(hypotf(s->accel_body_g[0],s->accel_body_g[1]),s->accel_body_g[2]);
    s->gravity_used=norm >= f->config.gravity_min_g && norm <= f->config.gravity_max_g;
    s->dt_s=0.0f;
    if (!f->continuous) {
        if (!s->gravity_used || s->epoch == UINT32_MAX || !flight_anchor(s)) {
            flight_invalidate(f,APP_FLIGHT_WAITING);
            return APP_FLIGHT_REJECTED;
        }
        ++s->epoch;
        f->continuous=true;
    } else {
        s->dt_s=(float)(input->timestamp_us-s->timestamp_us)*1e-6f;
        if (!flight_integrate(s,f->config.beta)) {
            flight_invalidate(f,APP_FLIGHT_INVALID);
            return APP_FLIGHT_REJECTED;
        }
    }
    s->timestamp_us=input->timestamp_us;
    s->age_us=(uint32_t)(now_us-input->timestamp_us);
    s->state=APP_FLIGHT_READY;
    s->valid=true;
    if (s->updates != UINT64_MAX) ++s->updates;
    flight_angles(s);
    return APP_FLIGHT_ACCEPTED;
}

bool app_flight_read(app_flight_handle_t f, uint64_t now_us, app_flight_snapshot_t *out)
{
    if (!f || !out) return false;
    (void)flight_refresh(f,now_us);
    *out=f->snapshot;
    return true;
}
