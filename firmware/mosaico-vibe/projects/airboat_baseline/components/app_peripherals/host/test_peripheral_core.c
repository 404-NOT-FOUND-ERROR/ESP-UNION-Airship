// SPDX-License-Identifier: Apache-2.0
#include "peripheral_core.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    uint8_t pca[256], bmp[256], bmp_address;
    bool have_pca, have_bmp, broken_off, fail_pca_read, fail_data;
    bool fail_pwm, fail_off, freeze_ready;
    bool body_present, body_cancel, body_cancel_during_upload, body_fail, body_ready;
    uint8_t body_id;
    unsigned body_writes, body_standby;
    uint16_t pulses[8];
    unsigned pulse_count;
    int probe_error;
    unsigned transfers, probes, pca_writes, bmp_writes, camera_probes;
} fixture_t;
static fixture_t f;
static peripheral_core_t c;

/* Host substitutes for the S31-only Bosch archive. Use the application's
 * actual callbacks so this checks which bus transactions can be sent. */
int8_t bmi270_init(struct bmi2_dev *dev)
{
    uint8_t data[32] = {0};
    assert(dev->read_write_len == sizeof(data));
    for (unsigned i = 0; i < 3; ++i) {
        const int8_t result = dev->write(0x5e, data, sizeof(data), dev->intf_ptr);
        if (result != BMI2_OK) return result;
    }
    return BMI2_OK;
}
int8_t bmi2_set_sensor_config(struct bmi2_sens_config *config, uint8_t count, struct bmi2_dev *dev)
{
    (void)dev;
    assert(count == 2 && config[0].type == BMI2_ACCEL && config[1].type == BMI2_GYRO);
    return BMI2_OK;
}
int8_t bmi2_sensor_enable(const uint8_t *sensors, uint8_t count, struct bmi2_dev *dev)
{
    (void)dev;
    assert(count == 2 && sensors[0] == BMI2_ACCEL && sensors[1] == BMI2_GYRO);
    return BMI2_OK;
}
int8_t bmi2_sensor_disable(const uint8_t *sensors, uint8_t count, struct bmi2_dev *dev)
{
    (void)sensors; (void)count; (void)dev;
    ++f.body_standby;
    return BMI2_OK;
}
int8_t bmi2_get_status(uint8_t *status, struct bmi2_dev *dev)
{
    return dev->read(BMI2_STATUS_ADDR, status, 1, dev->intf_ptr);
}
int8_t bmi2_get_sensor_data(struct bmi2_sens_data *data, struct bmi2_dev *dev)
{
    uint8_t unused = 0;
    const int8_t result = dev->read(BMI2_ACC_X_LSB_ADDR, &unused, 1, dev->intf_ptr);
    data->acc.z = -8192;
    data->gyr.x = 16384;
    return result;
}
static bool check_current(void *ctx) { (void)ctx; return !f.body_cancel; }
static void raw24(uint8_t *dest, uint32_t raw)
{
    dest[0] = (uint8_t)raw; dest[1] = (uint8_t)(raw >> 8); dest[2] = (uint8_t)(raw >> 16);
}
static void sample(float pressure, float temperature)
{
    raw24(f.bmp + 0x1d, (uint32_t)(int32_t)(temperature * 65536));
    raw24(f.bmp + 0x20, (uint32_t)(pressure * 64));
    f.bmp[0x27] |= 1;
}
static int probe(void *ctx, uint8_t address)
{
    (void)ctx; ++f.probes;
    if (address == 0x68) {
        ++f.camera_probes;
        return ESP_OK; /* Camera is present even without the external IMU. */
    }
    if (f.probe_error) return f.probe_error;
    return (address == 0x40 && f.have_pca) || (address == f.bmp_address && f.have_bmp) ||
        (address == 0x69 && f.body_present) ? ESP_OK : ESP_ERR_NOT_FOUND;
}
static int read_reg(void *ctx, uint8_t address, uint8_t reg, uint8_t *data, size_t n)
{
    (void)ctx; ++f.transfers;
    assert((size_t)reg + n <= 256);
    if (address == 0x69) {
        assert(n == 1);
        if (reg == BMI2_CHIP_ID_ADDR) *data = f.body_id;
        else if (reg == BMI2_STATUS_ADDR) *data = f.body_ready ? BMI2_DRDY_ACC | BMI2_DRDY_GYR : BMI2_DRDY_ACC;
        else if (f.body_fail) return ESP_ERR_TIMEOUT;
        return ESP_OK;
    }
    if (address == 0x40) {
        assert(n == 1); /* PCA auto increment is not assumed. */
        /* The broadcast register acknowledges reads but has no readable OFF bit. */
        if (reg == 0xfd) { *data = 0; return ESP_OK; }
        if (f.fail_pca_read && reg == 0x45) return ESP_ERR_TIMEOUT;
        *data = f.pca[reg]; return ESP_OK;
    }
    assert(address == f.bmp_address);
    if (f.fail_data && reg == 0x1d) return ESP_ERR_TIMEOUT;
    memcpy(data, f.bmp + reg, n);
    if(reg==0x27 && f.freeze_ready)*data&=(uint8_t)~1U;
    if (reg == 0x27) f.bmp[0x27] = 0; /* Clear-on-read status. */
    return ESP_OK;
}
static int write_reg(void *ctx, uint8_t address, uint8_t reg, const uint8_t *data, size_t n)
{
    (void)ctx; ++f.transfers;
    assert((size_t)reg + n <= 256);
    if (address == 0x69) {
        assert(reg == 0x5e && n == 32);
        ++f.body_writes;
        if (f.body_cancel_during_upload) f.body_cancel = true;
    } else if (address == 0x40) {
        ++f.pca_writes;
        if (reg == 0xfd) {
            assert(n == 1 && data[0] == 0x10);
            if (f.fail_off) return ESP_ERR_TIMEOUT;
            for (unsigned reg_off = 0x09; reg_off <= 0x45; reg_off += 4) {
                if (!f.broken_off || reg_off != 0x45) f.pca[reg_off] = data[0];
            }
        } else if (reg == 6) {
            assert(n == 4 && f.pca[0] == 0x20 && f.pca[1] == 4 && f.pca[0xfe] == 121);
            assert(data[0] == 0 && data[1] == 0 && data[3] < 0x10);
            for (unsigned off = 0x0d; off <= 0x45; off += 4) assert(f.pca[off] == 0x10);
            if (f.fail_pwm) return ESP_ERR_TIMEOUT;
            assert(f.pulse_count < sizeof(f.pulses) / sizeof(f.pulses[0]));
            f.pulses[f.pulse_count++] = (uint16_t)(data[2] | (data[3] << 8));
            memcpy(f.pca + reg, data, n);
        } else {
            assert(n == 1 && (reg == 0 || reg == 1 || reg == 0xfe));
            if (reg == 0xfe) assert(f.pca[0] & 0x10); /* Prescale requires sleep. */
            f.pca[reg] = *data;
        }
    } else {
        ++f.bmp_writes;
        assert(address == f.bmp_address);
        if (reg == 0x7e) {
            assert(n == 1 && data[0] == 0xb6);
            f.freeze_ready=false;
            f.bmp[0x27] = 0x10; f.bmp[0x28] = 2; f.bmp[0x37] = 0x80;
        } else memcpy(f.bmp + reg, data, n);
    }
    return ESP_OK;
}
static void delay(void *ctx, uint32_t us) { (void)ctx; assert(us <= 10000); }
static void setup(bool pca, bool bmp, uint8_t addr)
{
    memset(&f, 0, sizeof(f));
    f.have_pca = pca; f.have_bmp = bmp; f.bmp_address = addr;
    f.bmp[1] = 0x50; f.bmp[0x28] = 2; f.bmp[0x27] = 0x10; f.bmp[0x37] = 0x80;
    peripheral_io_t io = {.context = &f, .probe = probe, .read = read_reg, .write = write_reg,
        .delay_us = delay, .check_current = check_current, .external_imu_enabled=true};
    peripheral_core_init(&c, &io);
}
int main(void)
{
    setup(false, false, 0x47); assert(f.probes == 0);
    peripheral_core_begin(&c, 0);
    assert(c.value.pca == APP_PERIPHERAL_MISSING && c.value.bmp == APP_PERIPHERAL_MISSING);
    assert(!c.value.valid && f.pca_writes == 0 && f.bmp_writes == 0 && f.probes == 4);
    assert(c.value.body_imu.state == APP_PERIPHERAL_MISSING);
    assert(f.camera_probes == 0);
    peripheral_core_poll(&c, 99999999); assert(f.transfers == 0);
    puts("PASS absent boards and inert startup with camera address left untouched");

    setup(true, true, 0x47); peripheral_core_begin(&c, 1000);
    assert(c.value.pca == APP_PERIPHERAL_READY && c.value.pca_outputs_off && f.pca_writes == 1);
    assert(c.pca_off_verified == 16 && strcmp(c.pca_stage, "verified") == 0);
    assert(c.value.bmp == APP_PERIPHERAL_READY && c.value.bmp_address == 0x47 && c.value.bmp_chip_id == 0x50);
    assert(!c.value.valid);
    unsigned before = f.transfers;
    peripheral_core_poll(&c, 99999); assert(f.transfers == before);
    sample(101325, -5.5f); peripheral_core_poll(&c, 101000);
    assert(c.value.valid && c.value.samples == 1 && c.value.sampled_us == 101000);
    assert(!c.value.altitude_valid);
    assert(fabsf(c.value.pressure_pa - 101325) < .01f && fabsf(c.value.temperature_c + 5.5f) < .001f);
    for (uint64_t t=201000U;t<=501000U;t+=100000U) {
        sample(101325,24); peripheral_core_poll(&c,t);
    }
    assert(c.value.altitude_valid && fabsf(c.value.altitude_cm)<0.01f);
    sample(101323,24); peripheral_core_poll(&c,601000U);
    assert(c.value.altitude_cm>0.0f && c.value.vertical_speed_cm_s>0.0f);
    puts("PASS Bosch units, five-sample stable relative-zero baseline, upward pressure trend and filtering");

    peripheral_core_stop(&c);
    assert(!c.value.valid && !c.value.active && (f.bmp[0x37] & 3) == 0);
    before = f.transfers; peripheral_core_poll(&c, 9000000); assert(f.transfers == before);
    peripheral_core_begin(&c, 9000000);
    assert(c.value.bmp == APP_PERIPHERAL_READY && !c.value.valid && c.value.samples == 0);
    puts("PASS stop standby and warm reopen after consumed POR bit");

    setup(false, true, 0x46); peripheral_core_begin(&c, 0);
    assert(c.value.bmp == APP_PERIPHERAL_READY && c.value.bmp_address == 0x46);
    assert(c.value.pca == APP_PERIPHERAL_MISSING);
    puts("PASS alternate address and independent missing PCA");

    setup(true, true, 0x47); f.bmp[1] = 0x51; peripheral_core_begin(&c, 0);
    assert(c.value.bmp == APP_PERIPHERAL_WRONG_ID && f.bmp_writes == 0 && !c.value.valid);
    puts("PASS wrong identity never configured");

    setup(true, true, 0x47); f.probe_error = ESP_ERR_TIMEOUT; peripheral_core_begin(&c, 0);
    assert(f.probes == 1 && !f.transfers && c.value.bmp == APP_PERIPHERAL_ERROR);
    puts("PASS stuck shared bus stops scan without recovery/reset");

    setup(true, true, 0x47); f.broken_off = true; peripheral_core_begin(&c, 0);
    assert(c.value.pca == APP_PERIPHERAL_ERROR && !c.value.pca_outputs_off);
    assert(c.pca_off_verified == 15 && strcmp(c.pca_stage, "channel-not-off") == 0);
    assert(c.value.bmp == APP_PERIPHERAL_READY);
    puts("PASS PCA OFF readback failure is visible");

    setup(true, true, 0x47); f.fail_pca_read = true; peripheral_core_begin(&c, 0);
    assert(c.value.pca == APP_PERIPHERAL_ERROR && c.value.pca_error == ESP_ERR_TIMEOUT);
    assert(!c.value.pca_outputs_off && c.pca_off_verified == 15);
    assert(strcmp(c.pca_stage, "read-channel-off") == 0 && c.value.bmp == APP_PERIPHERAL_ERROR);
    puts("PASS late PCA read timeout is distinct from a channel not off");

    setup(true, true, 0x47); peripheral_core_begin(&c, 0);
    sample(101325, 24); peripheral_core_poll(&c, 500000); assert(c.value.valid);
    f.fail_data = true; sample(101325, 24); peripheral_core_poll(&c, 1000000);
    assert(!c.value.valid && c.value.bmp == APP_PERIPHERAL_ERROR && c.value.bmp_error == ESP_ERR_TIMEOUT);
    before = f.transfers; peripheral_core_poll(&c, 1100000);
    assert(f.transfers>before && !c.value.valid && !c.value.altitude_valid);
    peripheral_core_poll(&c,1200000);peripheral_core_poll(&c,1300000);
    before=f.transfers;peripheral_core_poll(&c,1400000);peripheral_core_poll(&c,3299999);
    assert(f.transfers==before && !c.value.valid && !c.value.altitude_valid);
    const unsigned writes=f.bmp_writes, probes=f.probes, pca_writes=f.pca_writes;
    sample(101325,24);peripheral_core_poll(&c,3300000);
    assert(f.transfers>before && !c.value.valid && c.pressure_retry_count==3);
    before=f.transfers;peripheral_core_poll(&c,3400000);peripheral_core_poll(&c,5299999);
    assert(f.transfers==before);
    f.fail_data=false;sample(101325,24);peripheral_core_poll(&c,5300000);
    assert(c.value.valid && !c.value.altitude_valid && c.value.sampled_us==5300000);
    for(unsigned i=1;i<5;++i){sample(101325,24);peripheral_core_poll(&c,5300000+i*100000);}
    assert(c.value.altitude_valid && f.bmp_writes==writes && f.probes==probes && f.pca_writes==pca_writes);
    peripheral_core_stop(&c);before=f.transfers;peripheral_core_poll(&c,99999999);assert(f.transfers==before);
    puts("PASS expired height stays invalid through bounded retries and 2s read-only health checks; fresh five-sample recovery needs no bus reset and explicit stop stays stopped");

    setup(true,true,0x47);peripheral_core_begin(&c,0);
    for(unsigned i=1;i<=5;++i){sample(101325,24);peripheral_core_poll(&c,i*100000);}
    assert(c.value.altitude_valid);
    f.fail_data=true;sample(101325,24);peripheral_core_poll(&c,600000);
    assert(c.value.valid && c.value.altitude_valid && c.value.sampled_us==500000 &&
        c.value.pressure_fault==APP_PRESSURE_FAULT_TRANSFER);
    f.fail_data=false;sample(101325,24);peripheral_core_poll(&c,700000);
    assert(c.value.valid && c.value.altitude_valid && c.value.pressure_recoveries==1);
    assert(c.value.altitude_cm==0 && c.value.sampled_us==700000);
    assert(c.value.altitude_valid && c.value.pressure_fault==APP_PRESSURE_FAULT_NONE);
    puts("PASS transient read failure preserves original fresh observation and stable height reference");

    f.fail_data=true;sample(101325,24);peripheral_core_poll(&c,800000);
    peripheral_core_poll(&c,900000);peripheral_core_poll(&c,1000000);
    assert(c.value.valid && c.value.sampled_us==700000);
    before=f.transfers;peripheral_core_poll(&c,1050000);
    assert(f.transfers==before && !c.value.valid && !c.value.altitude_valid);
    f.fail_data=false;sample(101325,24);peripheral_core_poll(&c,1100000);
    assert(c.value.valid && !c.value.altitude_valid && c.value.pressure_recoveries==2);
    for(unsigned i=1;i<5;++i){sample(101325,24);peripheral_core_poll(&c,1100000+i*100000);}
    assert(c.value.altitude_valid);
    puts("PASS retry cannot renew 350ms lease and recovery after expiry requires five fresh stable samples");

    setup(true,true,0x47);c.io.external_imu_enabled=false;peripheral_core_begin(&c,0);
    assert(c.value.body_imu.state==APP_PERIPHERAL_MISSING && !f.body_writes && !f.camera_probes);
    puts("PASS fixed-head firmware leaves absent external IMU unprobed");

    setup(true, true, 0x47); peripheral_core_begin(&c, 0);
    peripheral_core_poll(&c, 2500000);
    assert(!c.value.valid && c.value.bmp == APP_PERIPHERAL_ERROR && c.value.bmp_error == ESP_ERR_TIMEOUT);
    puts("PASS no first data-ready signal expires");

    peripheral_core_poll(&c,2600000);peripheral_core_poll(&c,2700000);peripheral_core_poll(&c,2800000);
    assert(c.pressure_retry_count==3 && !c.value.valid);
    before=f.transfers;peripheral_core_poll(&c,4799999);assert(f.transfers==before);
    peripheral_core_poll(&c,4800000);assert(f.transfers>before && !c.value.valid);
    sample(101325,24);peripheral_core_poll(&c,4900000);assert(c.value.valid && !c.value.altitude_valid);
    for(unsigned i=1;i<5;++i){sample(101325,24);peripheral_core_poll(&c,4900000+i*100000);}
    assert(c.value.altitude_valid);
    puts("PASS missing data-ready backs off after retry burst and recovers five-sample height when data resumes");

    setup(true,true,0x47);peripheral_core_begin(&c,0);
    for(unsigned i=1;i<=5;++i){sample(101325,24);peripheral_core_poll(&c,i*100000);}
    f.freeze_ready=true;
    peripheral_core_poll(&c,900000);
    for(unsigned i=1;i<=3;++i)peripheral_core_poll(&c,900000+i*100000);
    assert(!c.value.valid && !c.value.altitude_valid && c.pressure_retry_count==3);
    const unsigned frozen_writes=f.bmp_writes, frozen_pca=f.pca_writes, frozen_probes=f.probes;
    peripheral_core_poll(&c,3199999);assert(f.bmp_writes==frozen_writes);
    f.bmp[1]=0x51;peripheral_core_poll(&c,3200000);
    assert(f.bmp_writes==frozen_writes && !c.value.valid);
    f.bmp[1]=0x50;peripheral_core_poll(&c,5200000);
    assert(f.bmp_writes>frozen_writes && !f.freeze_ready && !c.value.valid && !c.value.altitude_valid);
    assert(f.pca_writes==frozen_pca && f.probes==frozen_probes && !f.camera_probes);
    for(unsigned i=1;i<=5;++i){sample(101325,24);peripheral_core_poll(&c,5200000+i*100000);}
    assert(c.value.valid && c.value.altitude_valid && c.value.pressure_recoveries==1);
    peripheral_core_stop(&c);before=f.transfers;peripheral_core_poll(&c,9000000);assert(before==f.transfers);
    puts("PASS frozen DRDY restarts only the reidentified BMP after cooldown; wrong ID blocks writes, five fresh samples restore height, explicit stop stays stopped");

    setup(true, true, 0x47); peripheral_core_begin(&c, 0);
    sample(101325, 24); peripheral_core_poll(&c, 500000); assert(c.value.valid);
    peripheral_core_poll(&c, 3000000); assert(!c.value.valid && c.value.bmp == APP_PERIPHERAL_ERROR);
    puts("PASS frozen data-ready signal expires last observation");

    setup(true, true, 0x47); peripheral_core_begin(&c, 0);
    sample(100, 24); peripheral_core_poll(&c, 500000);
    assert(!c.value.valid && c.value.bmp == APP_PERIPHERAL_ERROR);
    assert(c.value.pressure_fault==APP_PRESSURE_FAULT_VALUE && c.value.rejected_pressure_pa==100);
    sample(101325,24);peripheral_core_poll(&c,600000);
    assert(c.value.valid && !c.value.altitude_valid && c.value.pressure_recoveries==1);
    sample(100,24);peripheral_core_poll(&c,700000);
    for(unsigned i=0;i<3;++i){sample(100,24);peripheral_core_poll(&c,800000+i*100000);}
    before=f.transfers;sample(101325,24);peripheral_core_poll(&c,1200000);
    assert(f.transfers==before && !c.value.valid && !c.value.altitude_valid);
    sample(101325,24);peripheral_core_poll(&c,3000000);
    assert(c.value.valid && !c.value.altitude_valid && c.value.sampled_us==3000000);
    puts("PASS invalid pressure never enters flight and exhausted value retries recover only after cooldown");

    setup(true, true, 0x47);
    assert(!peripheral_core_servo_test(&c, 0));
    peripheral_core_begin(&c, 0);
    sample(101325, 24); peripheral_core_poll(&c, 500000);
    assert(f.pulse_count == 0 && c.value.servo == APP_SERVO_IDLE);
    assert(peripheral_core_servo_test(&c, 500000));
    assert(!peripheral_core_servo_test(&c, 510000));
    for (uint64_t t = 1100000; t <= 2900000; t += 600000) {
        sample(101325, 24); peripheral_core_poll(&c, t);
    }
    assert(f.pulse_count == 4 && f.pulses[0] == 307 && f.pulses[1] == 276 &&
        f.pulses[2] == 338 && f.pulses[3] == 307);
    assert(c.value.servo == APP_SERVO_COMPLETE && c.value.pca_outputs_off &&
        c.pca_off_verified == 16 && c.value.samples == 5);
    puts("PASS explicit bounded channel 0 motion with continued BMP sampling and 16 verified off");

    assert(peripheral_core_servo_test(&c, 3000000));
    peripheral_core_stop(&c);
    peripheral_core_poll(&c, 5000000);
    assert(c.value.servo == APP_SERVO_IDLE && c.value.pca_outputs_off && f.pulse_count == 5);
    assert(!peripheral_core_servo_test(&c, 5000000));
    puts("PASS stop cancels immediately with no remaining steps");

    setup(true, false, 0x47); peripheral_core_begin(&c,0U);
    assert(peripheral_core_head(&c,-15,1000U));
    assert(!c.value.pca_outputs_off && c.value.servo==APP_SERVO_RUNNING);
    assert(f.pulses[0]==276U);
    peripheral_core_poll(&c,1501000U);
    assert(c.value.servo==APP_SERVO_COMPLETE && c.value.pca_outputs_off);
    assert(peripheral_core_head(&c,15,1600000U));
    assert(f.pulses[1]==337U);
    peripheral_core_poll(&c,3100000U);
    assert(c.value.servo==APP_SERVO_COMPLETE && c.value.pca_outputs_off);
    puts("PASS manual head uses bounded channel-zero pulses and verifies OFF");

    setup(true, true, 0x47); peripheral_core_begin(&c, 0);
    assert(peripheral_core_servo_test(&c, 0));
    f.fail_pwm = true; peripheral_core_poll(&c, 600000);
    assert(c.value.servo == APP_SERVO_FAILED && c.value.pca_outputs_off && c.value.pca == APP_PERIPHERAL_ERROR);
    puts("PASS failed PWM write hard-disables every channel and refuses another test");
    assert(!peripheral_core_servo_test(&c, 700000));

    setup(true, true, 0x47); peripheral_core_begin(&c, 0);
    assert(peripheral_core_servo_test(&c, 0));
    f.fail_off = true; peripheral_core_stop(&c);
    assert(!c.value.active && c.value.servo == APP_SERVO_FAILED && !c.value.pca_outputs_off &&
        !(f.pca[9] & 0x10));
    puts("PASS failed shutdown remains visibly unconfirmed");

    setup(true, true, 0x47); peripheral_core_begin(&c, 0);
    assert(peripheral_core_servo_test(&c, 0));
    peripheral_core_poll(&c, 2700000);
    assert(c.value.servo == APP_SERVO_FAILED && c.value.pca_outputs_off && f.pulse_count == 1);
    puts("PASS late polling shuts down instead of replaying delayed steps");

    setup(true, true, 0x47);
    f.body_present = true; f.body_id = 0x23;
    peripheral_core_begin(&c, 1);
    assert(c.value.body_imu.state == APP_PERIPHERAL_WRONG_ID && !f.body_writes);
    assert(c.value.bmp == APP_PERIPHERAL_READY && c.value.pca_outputs_off);
    puts("PASS external IMU wrong chip stays unconfigured and other boards remain available");

    peripheral_core_stop(&c);
    f.body_id = 0x24;
    peripheral_core_begin(&c, 1);
    assert(c.value.body_imu.address == 0x69 && c.value.body_imu.state == APP_PERIPHERAL_READY);
    peripheral_core_poll(&c, 100001);
    assert(!c.value.body_imu.valid && !c.value.body_imu.samples);
    f.body_ready = true;
    sample(101325, 24);
    peripheral_core_poll(&c, 500001);
    assert(c.value.body_imu.valid && c.value.body_imu.sampled_us == 500001 && c.value.valid);
    assert(c.value.body_imu.accel_g[2] == -1.0f && c.value.body_imu.gyro_dps[0] == 250.0f);
    f.body_ready = false;
    peripheral_core_poll(&c, 1500001);
    assert(!c.value.body_imu.valid && c.value.body_imu.error == ESP_ERR_TIMEOUT);
    peripheral_core_stop(&c);
    assert(f.body_standby == 1);
    assert(f.camera_probes == 0);
    puts("PASS external IMU on 0x69, signed units, readiness, expiry and standby");

    setup(false, false, 0x47);
    f.body_present = f.body_ready = true; f.body_id = 0x24; f.body_fail = true;
    peripheral_core_begin(&c, 1);
    peripheral_core_poll(&c, 100001);
    assert(!c.value.body_imu.valid && c.value.body_imu.error == ESP_ERR_TIMEOUT);
    unsigned previous_transfers = f.transfers;
    peripheral_core_poll(&c, 200001);
    assert(f.transfers == previous_transfers);
    peripheral_core_stop(&c);
    puts("PASS external IMU transfer failure remains invalid until restart");
    f.body_fail = false;
    peripheral_core_begin(&c, 300001);
    peripheral_core_poll(&c, 400001);
    assert(c.value.body_imu.valid && c.value.body_imu.samples == 1);
    peripheral_core_stop(&c);
    assert(!c.value.body_imu.valid && f.body_standby == 2);
    puts("PASS explicit reopen restores external IMU with a fresh sample count");

    setup(false, false, 0x47);
    f.body_present = f.body_cancel_during_upload = true; f.body_id = 0x24;
    peripheral_core_begin(&c, 1);
    assert(c.value.body_imu.error == ESP_ERR_INVALID_STATE && f.body_writes == 1);
    peripheral_core_stop(&c);
    puts("PASS stopping during external IMU upload prevents subsequent configuration transfers");
    setup(true,true,0x47);peripheral_core_begin(&c,0);
    assert(peripheral_core_head(&c,10,100000));c.servo_hold=true;
    peripheral_core_poll(&c,1600000);
    assert(c.value.servo==APP_SERVO_HOLDING && !c.value.pca_outputs_off);
    peripheral_core_cancel_servo(&c);
    assert(c.value.servo==APP_SERVO_IDLE && c.value.pca_outputs_off && !c.servo_hold);
    puts("PASS follow holds calibrated channel-zero pose after settle; cancel verifies all outputs off");
    return 0;
}
