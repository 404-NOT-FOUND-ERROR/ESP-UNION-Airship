// SPDX-License-Identifier: Apache-2.0
#include "peripheral_core.h"

#define BODY_IMU_CHIP_ID 0x24U

/* The pinned espressif__bmi270_sensor archive exports Bosch's base initializer.
 * Keep the I2C interface owned by the peripheral worker, including during upload. */
extern int8_t bmi270_init(struct bmi2_dev *dev);

static bool check_current(peripheral_core_t *core)
{
    return !core->body_configuring || !core->io.check_current ||
           core->io.check_current(core->io.context);
}

static BMI2_INTF_RETURN_TYPE body_read(uint8_t reg, uint8_t *data, uint32_t length, void *context)
{
    peripheral_core_t *core = context;
    app_body_imu_diagnostic_t *sample = &core->value.body_imu;
    if (!check_current(core)) {
        sample->error = ESP_ERR_INVALID_STATE;
        return BMI2_E_COM_FAIL;
    }
    sample->error = core->io.read(core->io.context, sample->address, reg, data, length);
    return sample->error == ESP_OK ? BMI2_OK : BMI2_E_COM_FAIL;
}

static BMI2_INTF_RETURN_TYPE body_write(uint8_t reg, const uint8_t *data, uint32_t length, void *context)
{
    peripheral_core_t *core = context;
    app_body_imu_diagnostic_t *sample = &core->value.body_imu;
    if (!check_current(core)) {
        sample->error = ESP_ERR_INVALID_STATE;
        return BMI2_E_COM_FAIL;
    }
    sample->error = core->io.write(core->io.context, sample->address, reg, data, length);
    return sample->error == ESP_OK ? BMI2_OK : BMI2_E_COM_FAIL;
}

static void body_delay(uint32_t delay_us, void *context)
{
    peripheral_core_t *core = context;
    core->io.delay_us(core->io.context, delay_us);
}

static void read_failure(app_body_imu_diagnostic_t *sample)
{
    sample->valid = false;
    sample->state = APP_PERIPHERAL_ERROR;
    if (sample->error == ESP_OK) sample->error = ESP_FAIL;
}

static int8_t configure(peripheral_core_t *core)
{
    struct bmi2_dev *sensor = &core->body_sensor;
    *sensor = (struct bmi2_dev) {
        .intf = BMI2_I2C_INTF,
        .intf_ptr = core,
        .read = body_read,
        .write = body_write,
        .delay_us = body_delay,
        .read_write_len = BODY_IMU_TRANSFER_BYTES,
    };
    int8_t result = bmi270_init(sensor);
    if (result != BMI2_OK) return result;
    struct bmi2_sens_config config[] = {
        {.type = BMI2_ACCEL, .cfg.acc = {.odr = BMI2_ACC_ODR_25HZ,
            .range = BMI2_ACC_RANGE_4G, .bwp = BMI2_ACC_NORMAL_AVG4, .filter_perf = BMI2_PERF_OPT_MODE}},
        {.type = BMI2_GYRO, .cfg.gyr = {.odr = BMI2_GYR_ODR_25HZ,
            .range = BMI2_GYR_RANGE_500, .bwp = BMI2_GYR_NORMAL_MODE, .filter_perf = BMI2_PERF_OPT_MODE,
            .noise_perf = BMI2_POWER_OPT_MODE}},
    };
    result = bmi2_set_sensor_config(config, 2, sensor);
    if (result != BMI2_OK) return result;
    const uint8_t sensors[] = {BMI2_ACCEL, BMI2_GYRO};
    /* A failed enable may already have changed the power register. */
    core->body_needs_standby = true;
    return bmi2_sensor_enable(sensors, 2, sensor);
}

void body_imu_begin(peripheral_core_t *core)
{
    app_body_imu_diagnostic_t *sample = &core->value.body_imu;
    /* H1 shares its bus with the SC101IOT at 0x68. Even a read of register
     * zero there targets the camera, so the external IMU must use 0x69. */
    const uint8_t addresses[] = {BMI2_I2C_SEC_ADDR};
    sample->state = APP_PERIPHERAL_MISSING;
    core->body_configuring = true;
    for (unsigned i = 0; i < sizeof(addresses); ++i) {
        const uint8_t address = addresses[i];
        if (!check_current(core)) break;
        sample->error = core->io.probe(core->io.context, address);
        if (sample->error == ESP_ERR_NOT_FOUND) {
            sample->error = ESP_OK;
            continue;
        }
        if (sample->error != ESP_OK) {
            read_failure(sample);
            break;
        }
        sample->address = address;
        sample->chip_id = 0;
        if (body_read(BMI2_CHIP_ID_ADDR, &sample->chip_id, 1, core) != BMI2_OK) {
            read_failure(sample);
            break;
        }
        if (sample->chip_id != BODY_IMU_CHIP_ID) {
            sample->state = APP_PERIPHERAL_WRONG_ID;
            continue;
        }
        sample->api_error = configure(core);
        if (sample->api_error == BMI2_OK) {
            sample->state = APP_PERIPHERAL_READY;
            /* The first poll starts the sample deadline after the firmware upload. */
            core->body_started_us = 0;
        } else {
            read_failure(sample);
        }
        break;
    }
    core->body_configuring = false;
    if (sample->state == APP_PERIPHERAL_ERROR && core->body_needs_standby) {
        const int error = sample->error, api_error = sample->api_error;
        body_imu_stop(core);
        sample->error = error;
        sample->api_error = api_error;
    }
}

void body_imu_poll(peripheral_core_t *core, uint64_t now_us)
{
    app_body_imu_diagnostic_t *sample = &core->value.body_imu;
    if (sample->state != APP_PERIPHERAL_READY) return;
    if (!core->body_started_us) core->body_started_us = now_us;
    uint8_t status = 0;
    sample->api_error = bmi2_get_status(&status, &core->body_sensor);
    if (sample->api_error != BMI2_OK) {
        read_failure(sample);
        return;
    }
    const uint8_t ready = BMI2_DRDY_ACC | BMI2_DRDY_GYR;
    if ((status & ready) != ready) {
        const uint64_t last = sample->sampled_us ? sample->sampled_us : core->body_started_us;
        if (now_us - last >= BODY_IMU_FRESH_US) {
            sample->error = ESP_ERR_TIMEOUT;
            read_failure(sample);
        }
        return;
    }
    struct bmi2_sens_data data = {0};
    sample->api_error = bmi2_get_sensor_data(&data, &core->body_sensor);
    if (sample->api_error != BMI2_OK) {
        read_failure(sample);
        return;
    }
    const float accel_scale = 4.0f / 32768.0f;
    const float gyro_scale = 500.0f / 32768.0f;
    sample->accel_g[0] = data.acc.x * accel_scale;
    sample->accel_g[1] = data.acc.y * accel_scale;
    sample->accel_g[2] = data.acc.z * accel_scale;
    sample->gyro_dps[0] = data.gyr.x * gyro_scale;
    sample->gyro_dps[1] = data.gyr.y * gyro_scale;
    sample->gyro_dps[2] = data.gyr.z * gyro_scale;
    sample->sampled_us = now_us;
    ++sample->samples;
    sample->valid = true;
}

void body_imu_stop(peripheral_core_t *core)
{
    app_body_imu_diagnostic_t *sample = &core->value.body_imu;
    sample->valid = false;
    if (!core->body_needs_standby) return;
    core->body_needs_standby = false;
    const uint8_t sensors[] = {BMI2_ACCEL, BMI2_GYRO};
    sample->api_error = bmi2_sensor_disable(sensors, 2, &core->body_sensor);
    if (sample->api_error != BMI2_OK) read_failure(sample);
}
