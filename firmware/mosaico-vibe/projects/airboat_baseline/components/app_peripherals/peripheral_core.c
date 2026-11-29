// SPDX-License-Identifier: Apache-2.0
#include "peripheral_core.h"
#include <math.h>
#include <string.h>

#define PCA_ADDRESS 0x40U
#define PCA_MODE1 0x00U
#define PCA_MODE2 0x01U
#define PCA_LED0_ON_L 0x06U
#define PCA_ALL_LED_OFF_H 0xFDU
#define PCA_PRESCALE 0xFEU
#define PCA_MODE1_AI 0x20U
#define PCA_MODE1_SLEEP 0x10U
#define PCA_MODE1_EXTCLK 0x40U
#define PCA_MODE2_OUTDRV 0x04U
#define PCA_50HZ_PRESCALE 121U
#define PCA_LED0_OFF_H 0x09U
#define PCA_LED_REGISTER_STRIDE 4U
#define PCA_CHANNEL_COUNT 16U
#define PCA_FULL_OFF 0x10U
#define SERVO_STEP_US 550000ULL
#define SERVO_LIMIT_US 2600000ULL
#define BMP581_ID 0x50U
#define BMP_BASELINE_STABLE_RANGE_PA 1.5f
#define BMP_RECOVERY_INTERVAL_US 100000ULL
#define BMP_RECOVERY_ATTEMPTS 3U
#define BMP_RECOVERY_COOLDOWN_US 2000000ULL

/* Nominal 50 Hz, 25 MHz oscillator; approximately 1.50 / 1.35 / 1.65 ms. */
static const uint16_t servo_ticks[] = {307, 276, 338, 307};

static BMP5_INTF_RET_TYPE sensor_read(uint8_t reg, uint8_t *data, uint32_t n, void *ctx)
{
    peripheral_core_t *c = ctx;
    if(c->io.check_current && !c->io.check_current(c->io.context))return BMP5_E_COM_FAIL;
    c->value.bmp_error = c->io.read(c->io.context, c->value.bmp_address, reg, data, n);
    return c->value.bmp_error == ESP_OK ? BMP5_INTF_RET_SUCCESS : BMP5_E_COM_FAIL;
}
static BMP5_INTF_RET_TYPE sensor_write(uint8_t reg, const uint8_t *data, uint32_t n, void *ctx)
{
    peripheral_core_t *c = ctx;
    if(c->io.check_current && !c->io.check_current(c->io.context))return BMP5_E_COM_FAIL;
    c->value.bmp_error = c->io.write(c->io.context, c->value.bmp_address, reg, data, n);
    return c->value.bmp_error == ESP_OK ? BMP5_INTF_RET_SUCCESS : BMP5_E_COM_FAIL;
}
static void sensor_delay(uint32_t us, void *ctx)
{
    peripheral_core_t *c = ctx;
    c->io.delay_us(c->io.context, us);
}

static int bmp_configure(peripheral_core_t *c)
{
    const uint8_t reset = BMP5_SOFT_RESET_CMD;
    int8_t result = bmp5_set_regs(BMP5_REG_CMD, &reset, 1, &c->sensor);
    if (result == BMP5_OK) {
        sensor_delay(BMP5_DELAY_US_SOFT_RESET, c);
        result = bmp5_init(&c->sensor);
    }
    if (result == BMP5_OK) result = bmp5_set_power_mode(BMP5_POWERMODE_STANDBY, &c->sensor);
    if (result == BMP5_OK) result = bmp5_get_osr_odr_press_config(&c->config, &c->sensor);
    if (result == BMP5_OK) {
        c->config.odr = BMP5_ODR_10_HZ;
        c->config.osr_t = BMP5_OVERSAMPLING_2X;
        c->config.osr_p = BMP5_OVERSAMPLING_16X;
        c->config.press_en = BMP5_ENABLE;
        result = bmp5_set_osr_odr_press_config(&c->config, &c->sensor);
    }
    if (result == BMP5_OK) {
        struct bmp5_int_source_select sources = {.drdy_en = BMP5_ENABLE};
        result = bmp5_int_source_select(&sources, &c->sensor);
    }
    if (result == BMP5_OK) result = bmp5_set_power_mode(BMP5_POWERMODE_NORMAL, &c->sensor);
    c->value.bmp_api_error = result;
    return result == BMP5_OK ? ESP_OK : ESP_FAIL;
}
void peripheral_core_init(peripheral_core_t *c, const peripheral_io_t *io)
{
    memset(c, 0, sizeof(*c));
    c->io = *io;
}
static int pca_write(peripheral_core_t *c, uint8_t reg, uint8_t value)
{
    return c->io.write(c->io.context, PCA_ADDRESS, reg, &value, 1);
}
static int pca_all_off(peripheral_core_t *c)
{
    c->pca_off_verified = 0;
    c->pca_stage = "write-all-off";
    int err = pca_write(c, PCA_ALL_LED_OFF_H, PCA_FULL_OFF);
    if (err != ESP_OK) return err;

    /* The ALL_LED_OFF_H control bits are write-only (NXP Table 10).
     * Check each readable LEDn_OFF_H that the broadcast write loads. */
    c->pca_stage = "read-channel-off";
    for (unsigned channel = 0; channel < PCA_CHANNEL_COUNT; ++channel) {
        uint8_t actual = 0;
        const uint8_t reg = PCA_LED0_OFF_H + PCA_LED_REGISTER_STRIDE * channel;
        err = c->io.read(c->io.context, PCA_ADDRESS, reg, &actual, 1);
        if (err != ESP_OK) return err;
        if (!(actual & PCA_FULL_OFF)) {
            c->pca_stage = "channel-not-off";
            return ESP_FAIL;
        }
        ++c->pca_off_verified;
    }
    c->pca_stage = "verified";
    return ESP_OK;
}

static void detect_pca(peripheral_core_t *c)
{
    app_peripherals_snapshot_t *v = &c->value;
    c->pca_stage = "probe";
    c->pca_off_verified = 0;
    v->pca_error = c->io.probe(c->io.context, PCA_ADDRESS);
    if (v->pca_error != ESP_OK) {
        v->pca = v->pca_error == ESP_ERR_NOT_FOUND ? APP_PERIPHERAL_MISSING : APP_PERIPHERAL_ERROR;
        return;
    }
    c->pca_stage = "mode1";
    v->pca_error = c->io.read(c->io.context, PCA_ADDRESS, PCA_MODE1, &v->pca_mode1, 1);
    if (v->pca_error == ESP_OK) {
        c->pca_stage = "mode2";
        v->pca_error = c->io.read(c->io.context, PCA_ADDRESS, PCA_MODE2, &v->pca_mode2, 1);
    }
    if (v->pca_error == ESP_OK) v->pca_error = pca_all_off(c);
    v->pca_outputs_off = v->pca_error == ESP_OK;
    v->pca = v->pca_outputs_off ? APP_PERIPHERAL_READY : APP_PERIPHERAL_ERROR;
}
static int servo_write(peripheral_core_t *c, unsigned step)
{
    const uint16_t ticks = c->servo_manual ?
        (uint16_t)((1500+c->servo_target_deg*10)*4096/20000) : servo_ticks[step];
    const uint8_t pwm[] = {0, 0, (uint8_t)ticks, (uint8_t)(ticks >> 8)};
    /* AI and change-on-STOP are configured while all channels are off. */
    return c->io.write(c->io.context, PCA_ADDRESS, PCA_LED0_ON_L, pwm, sizeof(pwm));
}
static void servo_finish(peripheral_core_t *c, app_servo_state_t result, int error)
{
    app_peripherals_snapshot_t *v = &c->value;
    const int off_error = pca_all_off(c);
    v->pca_outputs_off = off_error == ESP_OK;
    v->servo = off_error == ESP_OK ? result : APP_SERVO_FAILED;
    if (error != ESP_OK || off_error != ESP_OK) {
        v->pca = APP_PERIPHERAL_ERROR;
        v->pca_error = off_error != ESP_OK ? off_error : error;
    }
}
bool peripheral_core_servo_test(peripheral_core_t *c, uint64_t now_us)
{
    app_peripherals_snapshot_t *v = &c->value;
    if (!v->active || v->pca != APP_PERIPHERAL_READY || !v->pca_outputs_off ||
        v->servo == APP_SERVO_RUNNING || v->servo == APP_SERVO_FAILED) return false;
    /* EXTCLK is sticky until power cycle; pulse widths require the internal oscillator. */
    if (v->pca_mode1 & PCA_MODE1_EXTCLK) {
        v->servo = APP_SERVO_FAILED;
        v->pca_error = ESP_ERR_INVALID_STATE;
        v->pca = APP_PERIPHERAL_ERROR;
        return false;
    }
    v->servo = APP_SERVO_RUNNING;
    c->servo_step = 0;
    int error = pca_write(c, PCA_MODE1, PCA_MODE1_AI | PCA_MODE1_SLEEP);
    if (error == ESP_OK) error = pca_write(c, PCA_PRESCALE, PCA_50HZ_PRESCALE);
    if (error == ESP_OK) error = pca_write(c, PCA_MODE2, PCA_MODE2_OUTDRV);
    if (error == ESP_OK) error = pca_write(c, PCA_MODE1, PCA_MODE1_AI);
    if (error == ESP_OK) {
        c->io.delay_us(c->io.context, 500);
        v->pca_outputs_off = false;
        error = servo_write(c, c->servo_step);
    }
    if (error != ESP_OK) {
        servo_finish(c, APP_SERVO_FAILED, error);
        return false;
    }
    c->servo_step_us = now_us + SERVO_STEP_US;
    c->servo_limit_us = now_us + SERVO_LIMIT_US;
    return true;
}

bool peripheral_core_head(peripheral_core_t *c,int degrees,uint64_t now_us)
{
    if (degrees < -15 || degrees > 15) return false;
    c->servo_manual=true;
    c->servo_target_deg=degrees;
    if (!c->value.active || c->value.pca!=APP_PERIPHERAL_READY || !c->value.pca_outputs_off ||
        c->value.servo==APP_SERVO_RUNNING || (c->value.pca_mode1&PCA_MODE1_EXTCLK)) {
        c->servo_manual=false;return false;
    }
    c->value.servo=APP_SERVO_RUNNING;
    const uint8_t sleep=PCA_MODE1_AI|PCA_MODE1_SLEEP,awake=PCA_MODE1_AI;
    int error=c->io.write(c->io.context,PCA_ADDRESS,PCA_MODE1,&sleep,1);
    if (error==ESP_OK) error=pca_write(c,PCA_PRESCALE,PCA_50HZ_PRESCALE);
    if (error==ESP_OK) error=pca_write(c,PCA_MODE2,PCA_MODE2_OUTDRV);
    if (error==ESP_OK) error=c->io.write(c->io.context,PCA_ADDRESS,PCA_MODE1,&awake,1);
    if (error==ESP_OK) {
        c->io.delay_us(c->io.context,500);
        c->value.pca_outputs_off=false;
        error=servo_write(c,0);
    }
    if (error!=ESP_OK) { servo_finish(c,APP_SERVO_FAILED,error);c->servo_manual=false;return false; }
    c->servo_step_us=now_us+1500000U;
    c->servo_limit_us=now_us+2000000U;
    c->value.pca_mode1=awake;
    return true;
}
static void servo_poll(peripheral_core_t *c, uint64_t now_us)
{
    if (c->value.servo != APP_SERVO_RUNNING || now_us < c->servo_step_us) return;
    if (now_us >= c->servo_limit_us) {
        servo_finish(c, APP_SERVO_FAILED, ESP_ERR_TIMEOUT);
    } else if(c->servo_manual && c->servo_hold) {
        c->value.servo=APP_SERVO_HOLDING;
    } else if (c->servo_manual || ++c->servo_step == sizeof(servo_ticks) / sizeof(servo_ticks[0])) {
        servo_finish(c, APP_SERVO_COMPLETE, ESP_OK);
        c->servo_manual=false;
    } else {
        const int error = servo_write(c, c->servo_step);
        if (error != ESP_OK) servo_finish(c, APP_SERVO_FAILED, error);
        else c->servo_step_us = now_us + SERVO_STEP_US;
    }
}
static bool detect_bmp(peripheral_core_t *c)
{
    static const uint8_t candidates[] = {0x47, 0x46};
    app_peripherals_snapshot_t *v = &c->value;
    v->bmp = APP_PERIPHERAL_MISSING;
    for (unsigned i = 0; i < sizeof(candidates); ++i) {
        int error = c->io.probe(c->io.context, candidates[i]);
        if (error == ESP_ERR_NOT_FOUND) continue;
        if (error != ESP_OK) { v->bmp_error = error; v->bmp = APP_PERIPHERAL_ERROR; return false; }
        uint8_t id = 0;
        error = c->io.read(c->io.context, candidates[i], BMP5_REG_CHIP_ID, &id, 1);
        if (error != ESP_OK) { v->bmp_error = error; v->bmp = APP_PERIPHERAL_ERROR; return false; }
        v->bmp_address = candidates[i]; v->bmp_chip_id = id;
        if (id != BMP581_ID) { v->bmp = APP_PERIPHERAL_WRONG_ID; continue; }
        c->sensor = (struct bmp5_dev) {
            .intf = BMP5_I2C_INTF, .intf_ptr = c,
            .read = sensor_read, .write = sensor_write, .delay_us = sensor_delay,
        };
        /* Reset only the identified BMP581. The SensorAPI init consumes the POR
         * status bit, so a warm re-open needs a new sensor reset before init. */
        const int result = bmp_configure(c);
        v->bmp = result == ESP_OK ? APP_PERIPHERAL_READY : APP_PERIPHERAL_ERROR;
        return result == ESP_OK;
    }
    return false;
}
void peripheral_core_begin(peripheral_core_t *c, uint64_t now_us)
{
    c->value = (app_peripherals_snapshot_t) {.active = true};
    detect_pca(c);
    /* A stuck shared bus stops the whole attempt; no repeated scan/recovery. */
    if (c->value.pca_error == ESP_ERR_TIMEOUT) {
        c->value.bmp = APP_PERIPHERAL_ERROR;
        c->value.bmp_error = ESP_ERR_TIMEOUT;
        c->value.body_imu.state = APP_PERIPHERAL_ERROR;
        c->value.body_imu.error = ESP_ERR_TIMEOUT;
        return;
    }
    (void)detect_bmp(c);
    c->started_us = now_us;
    c->next_sample_us = now_us + PERIPHERAL_SAMPLE_US;
    c->baseline_pressure_sum_pa = 0.0f;
    c->baseline_pressure_min_pa = INFINITY;
    c->baseline_pressure_max_pa = -INFINITY;
    c->baseline_stable_samples = 0U;
    c->pressure_retry_count = 0U;
    c->altitude_baseline_pa = 0.0f;
    c->altitude_filtered_cm = 0.0f;
    c->vertical_speed_filtered_cm_s = 0.0f;
    c->altitude_previous_us = 0U;
    if (c->value.bmp_error == ESP_ERR_TIMEOUT) {
        c->value.body_imu.state = APP_PERIPHERAL_ERROR;
        c->value.body_imu.error = ESP_ERR_TIMEOUT;
    } else if(c->io.external_imu_enabled)body_imu_begin(c);
    else c->value.body_imu.state=APP_PERIPHERAL_MISSING;
}
static void pressure_failure(peripheral_core_t *c,app_pressure_fault_t fault,uint64_t now_us)
{
    app_peripherals_snapshot_t *v=&c->value;
    /* Reject this read without renewing the preceding observation. Its original
     * 350 ms lease may bridge one transient error; expiry still stops flight. */
    const bool fresh=v->valid && v->sampled_us && now_us>=v->sampled_us &&
        now_us-v->sampled_us<PERIPHERAL_FRESH_US;
    v->bmp=APP_PERIPHERAL_ERROR;
    v->pressure_fault=fault;
    ++v->pressure_failures;
    if(v->bmp_error==ESP_OK)v->bmp_error=fault==APP_PRESSURE_FAULT_NO_DATA ? ESP_ERR_TIMEOUT : ESP_FAIL;
    c->next_sample_us=now_us+(c->pressure_retry_count>=BMP_RECOVERY_ATTEMPTS ?
        BMP_RECOVERY_COOLDOWN_US : BMP_RECOVERY_INTERVAL_US);
    if(!fresh) {
        v->valid=v->altitude_valid=false;
        c->baseline_stable_samples=0;
        c->baseline_pressure_sum_pa=0.0f;
        c->baseline_pressure_min_pa=INFINITY;c->baseline_pressure_max_pa=-INFINITY;
        c->altitude_baseline_pa=0.0f;c->altitude_previous_us=0;
    }
}

void peripheral_core_poll(peripheral_core_t *c, uint64_t now_us)
{
    app_peripherals_snapshot_t *v = &c->value;
    if (v->active) { servo_poll(c, now_us); body_imu_poll(c,now_us); }
    if(v->valid && (!v->sampled_us || now_us<v->sampled_us || now_us-v->sampled_us>=PERIPHERAL_FRESH_US)) {
        v->valid=v->altitude_valid=false;
        c->baseline_stable_samples=0;c->baseline_pressure_sum_pa=0.0f;
        c->baseline_pressure_min_pa=INFINITY;c->baseline_pressure_max_pa=-INFINITY;
        c->altitude_baseline_pa=0.0f;c->altitude_previous_us=0;
    }
    /* Only a previously configured BMP may recover. After the short retry
     * burst, check once per cooldown. A responding BMP with frozen DRDY may
     * restart its own measurement; other shared devices are never reset or
     * reprobed. Old observations cannot renew a lease or rearm propulsion. */
    const bool recovering=v->bmp==APP_PERIPHERAL_ERROR &&
        v->pressure_fault!=APP_PRESSURE_FAULT_NONE;
    if (!v->active || (v->bmp != APP_PERIPHERAL_READY && !recovering) || now_us < c->next_sample_us) return;
    const bool cooldown_check=recovering && c->pressure_retry_count>=BMP_RECOVERY_ATTEMPTS;
    if(recovering && c->pressure_retry_count<BMP_RECOVERY_ATTEMPTS)++c->pressure_retry_count;
    c->next_sample_us=now_us+(recovering && c->pressure_retry_count>=BMP_RECOVERY_ATTEMPTS ?
        BMP_RECOVERY_COOLDOWN_US : PERIPHERAL_SAMPLE_US);
    uint8_t interrupt = 0;
    int8_t result = bmp5_get_interrupt_status(&interrupt, &c->sensor);
    struct bmp5_sensor_data data = {0};
    if (result == BMP5_OK && !(interrupt & BMP5_INT_ASSERTED_DRDY)) {
        if(cooldown_check) {
            /* Only a responding, positively reidentified BMP may be reset.
             * Never reset the shared bus/PCA or publish cached data as fresh. */
            uint8_t id=0;
            if(sensor_read(BMP5_REG_CHIP_ID,&id,1,c)==BMP5_INTF_RET_SUCCESS && id==BMP581_ID &&
                bmp_configure(c)==ESP_OK) {
                c->pressure_retry_count=0;
                c->next_sample_us=now_us+PERIPHERAL_SAMPLE_US;
                return;
            }
        }
        const uint64_t last = v->sampled_us ? v->sampled_us : c->started_us;
        if (now_us - last > PERIPHERAL_FRESH_US) {
            pressure_failure(c,APP_PRESSURE_FAULT_NO_DATA,now_us);
        }
        return;
    }
    if (result == BMP5_OK) result = bmp5_get_sensor_data(&data, &c->config, &c->sensor);
    v->bmp_api_error = result;
    if (result != BMP5_OK || !isfinite(data.pressure) || !isfinite(data.temperature) ||
        data.pressure < 30000 || data.pressure > 125000 || data.temperature < -40 || data.temperature > 85) {
        if(result==BMP5_OK) {
            v->rejected_pressure_pa=data.pressure;
            v->rejected_temperature_c=data.temperature;
        }
        pressure_failure(c,result!=BMP5_OK ? APP_PRESSURE_FAULT_TRANSFER : APP_PRESSURE_FAULT_VALUE,now_us);
        return;
    }
    if(recovering)++v->pressure_recoveries;
    v->bmp=APP_PERIPHERAL_READY;v->bmp_error=ESP_OK;v->pressure_fault=APP_PRESSURE_FAULT_NONE;
    c->pressure_retry_count=0;
    c->next_sample_us=now_us+PERIPHERAL_SAMPLE_US;
    v->pressure_pa = data.pressure; v->temperature_c = data.temperature;
    v->sampled_us = now_us; ++v->samples; v->valid = true;
    if (!v->altitude_valid) {
        c->baseline_pressure_sum_pa += data.pressure;
        if (data.pressure < c->baseline_pressure_min_pa) c->baseline_pressure_min_pa = data.pressure;
        if (data.pressure > c->baseline_pressure_max_pa) c->baseline_pressure_max_pa = data.pressure;
        ++c->baseline_stable_samples;
        if (c->baseline_stable_samples >= BMP_BASELINE_SAMPLES &&
            c->baseline_pressure_max_pa - c->baseline_pressure_min_pa <= BMP_BASELINE_STABLE_RANGE_PA) {
            c->altitude_baseline_pa = c->baseline_pressure_sum_pa / c->baseline_stable_samples;
            c->altitude_filtered_cm=0.0f;
            c->vertical_speed_filtered_cm_s=0.0f;
            c->altitude_previous_us=now_us;
            v->altitude_cm=0.0f;
            v->vertical_speed_cm_s=0.0f;
            v->altitude_valid=true;
        } else if (c->baseline_pressure_max_pa - c->baseline_pressure_min_pa > BMP_BASELINE_STABLE_RANGE_PA) {
            c->baseline_pressure_sum_pa=data.pressure;
            c->baseline_pressure_min_pa=data.pressure;
            c->baseline_pressure_max_pa=data.pressure;
            c->baseline_stable_samples=1U;
        }
    } else if (c->altitude_baseline_pa>0.0f && now_us>c->altitude_previous_us) {
        const float relative_cm=4433000.0f*(1.0f-powf(data.pressure/c->altitude_baseline_pa,0.19029495f));
        const float dt=(float)(now_us-c->altitude_previous_us)/1000000.0f;
        const float previous=c->altitude_filtered_cm;
        c->altitude_filtered_cm+=0.25f*(relative_cm-c->altitude_filtered_cm);
        const float rate=(c->altitude_filtered_cm-previous)/dt;
        c->vertical_speed_filtered_cm_s+=0.25f*(rate-c->vertical_speed_filtered_cm_s);
        c->altitude_previous_us=now_us;
        v->altitude_cm=c->altitude_filtered_cm;
        v->vertical_speed_cm_s=c->vertical_speed_filtered_cm_s;
    }
}
void peripheral_core_cancel_servo(peripheral_core_t *c)
{
    if (c->value.servo==APP_SERVO_RUNNING || c->value.servo==APP_SERVO_HOLDING)
        servo_finish(c,APP_SERVO_IDLE,ESP_OK);
    c->servo_manual=c->servo_hold=false;
}

void peripheral_core_stop(peripheral_core_t *c)
{
    peripheral_core_cancel_servo(c);
    body_imu_stop(c);
    /* Only a responsive configured sensor gets a standby request, on its worker.
     * A failed/stuck shared bus is not retried during navigation. */
    if (c->value.active && c->value.bmp == APP_PERIPHERAL_READY) {
        const int8_t result = bmp5_set_power_mode(BMP5_POWERMODE_STANDBY, &c->sensor);
        if (result != BMP5_OK) {
            c->value.bmp_api_error = result; c->value.bmp = APP_PERIPHERAL_ERROR;
        }
    }
    c->value.active = false; c->value.valid = false; c->value.altitude_valid=false;
    c->altitude_baseline_pa=0.0f; c->altitude_filtered_cm=0.0f;
    c->vertical_speed_filtered_cm_s=0.0f; c->altitude_previous_us=0U;
    c->baseline_pressure_sum_pa=0.0f; c->baseline_pressure_min_pa=INFINITY;
    c->baseline_pressure_max_pa=-INFINITY; c->baseline_stable_samples=0U;
}
