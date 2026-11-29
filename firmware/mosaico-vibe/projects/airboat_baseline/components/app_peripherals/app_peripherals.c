// SPDX-License-Identifier: Apache-2.0
#include "app_peripherals.h"
#include "peripheral_core.h"
#include <stdlib.h>
#include <string.h>
#include "bsp/subboard.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define TRANSFER_TIMEOUT_MS 25
#define REGISTER_PAYLOAD_MAX 32U
#define SERVO_BENCH_SETTLE_US 2600000ULL
#define PERIPHERAL_TASK_PRIORITY 6U
struct app_peripherals {
    portMUX_TYPE lock;
    peripheral_core_t core;
    app_peripherals_snapshot_t published;
    i2c_master_bus_handle_t bus;
    i2c_master_dev_handle_t devices[4];
    uint8_t tx[REGISTER_PAYLOAD_MAX + 1];
    uint32_t request_epoch, discovery_epoch;
    bool requested, servo_pending;
    app_motor_control_handle_t motor;
    app_motor_control_manual_snapshot_t motor_state;
    uint64_t head_requested_us, head_settle_us;
    bool head_pending, head_manual, head_cancel, head_follow, head_settled;
    int16_t head_target_deg;
};
static int slot(uint8_t address)
{
    switch (address) {
    case 0x40: return 0;
    case 0x47: return 1;
    case 0x46: return 2;
    case BMI2_I2C_SEC_ADDR: return 3;
    default: return -1;
    }
}
_Static_assert(BODY_IMU_TRANSFER_BYTES <= REGISTER_PAYLOAD_MAX, "BMI270 upload must fit the transmit buffer");
static int probe(void *ctx, uint8_t address)
{
    struct app_peripherals *s = ctx;
    if (!s->bus) return ESP_ERR_INVALID_STATE;
    int index = slot(address);
    if (index < 0) return ESP_ERR_INVALID_ARG;
    esp_err_t error = i2c_master_probe(s->bus, address, TRANSFER_TIMEOUT_MS);
    if (error != ESP_OK || s->devices[index]) return error;
    const i2c_device_config_t config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = address,
        .scl_speed_hz = 100000,
    };
    return i2c_master_bus_add_device(s->bus, &config, &s->devices[index]);
}
static int read_register(void *ctx, uint8_t address, uint8_t reg, uint8_t *data, size_t n)
{
    struct app_peripherals *s = ctx;
    int index = slot(address);
    if (index < 0 || !s->devices[index] || !data || !n) return ESP_ERR_INVALID_ARG;
    return i2c_master_transmit_receive(s->devices[index], &reg, 1, data, n, TRANSFER_TIMEOUT_MS);
}
static int write_register(void *ctx, uint8_t address, uint8_t reg, const uint8_t *data, size_t n)
{
    struct app_peripherals *s = ctx;
    int index = slot(address);
    if (index < 0 || !s->devices[index] || !data || !n || n > REGISTER_PAYLOAD_MAX)
        return ESP_ERR_INVALID_ARG;
    s->tx[0] = reg;
    memcpy(s->tx + 1, data, n);
    return i2c_master_transmit(s->devices[index], s->tx, n + 1, TRANSFER_TIMEOUT_MS);
}
static void delay_us(void *ctx, uint32_t us)
{
    (void)ctx;
    if (us >= 1000) {
        /* The 100 Hz tick would round Bosch's 2 ms reset wait down to zero.
         * Round up and allow one extra tick for the current tick's phase. */
        const TickType_t ticks = (TickType_t)(((uint64_t)us * configTICK_RATE_HZ + 999999ULL) / 1000000ULL);
        vTaskDelay(ticks + 1);
    } else esp_rom_delay_us(us);
}
static bool discovery_current(void *ctx)
{
    struct app_peripherals *s = ctx;
    portENTER_CRITICAL(&s->lock);
    const bool current = s->request_epoch == s->discovery_epoch && s->requested;
    portEXIT_CRITICAL(&s->lock);
    return current;
}
static void sample_task(void *ctx)
{
    struct app_peripherals *s = ctx;
    uint32_t applied_epoch = 0;
    for (;;) {
        portENTER_CRITICAL(&s->lock);
        uint32_t epoch = s->request_epoch;
        bool requested = s->requested;
        bool servo_pending = s->servo_pending;
        const bool head_cancel=s->head_cancel;
        s->head_cancel=false;
        portEXIT_CRITICAL(&s->lock);
        uint64_t now = (uint64_t)esp_timer_get_time();
        if (epoch != applied_epoch) {
            const bool stopping_servo = s->core.value.servo == APP_SERVO_RUNNING;
            peripheral_core_stop(&s->core);
            if (stopping_servo) {
                ESP_LOGI("airboat_periph", "servo-cancel off=%u err=%d",
                    s->core.value.pca_outputs_off, s->core.value.pca_error);
            }
            if (requested) {
                s->discovery_epoch = epoch;
                peripheral_core_begin(&s->core, now);
                now = (uint64_t)esp_timer_get_time();
            }
            applied_epoch = epoch;
            ESP_LOGI("airboat_periph", "check active=%u pca=%u off=%u stage=%s channels=%u bmp=%u addr=0x%02x id=0x%02x err=%d/%d api=%d",
                requested, s->core.value.pca, s->core.value.pca_outputs_off,
                s->core.pca_stage, s->core.pca_off_verified, s->core.value.bmp,
                s->core.value.bmp_address, s->core.value.bmp_chip_id, s->core.value.pca_error,
                s->core.value.bmp_error, s->core.value.bmp_api_error);
            const app_body_imu_diagnostic_t *body = &s->core.value.body_imu;
            ESP_LOGI("airboat_periph", "body-imu active=%u state=%u addr=0x%02x id=0x%02x err=%d api=%d",
                requested, body->state, body->address, body->chip_id, body->error, body->api_error);
        }
        if (requested && discovery_current(s)) {
            if (head_cancel) peripheral_core_cancel_servo(&s->core);
            const app_servo_state_t before = s->core.value.servo;
            if (servo_pending) {
                portENTER_CRITICAL(&s->lock);
                bool current = s->request_epoch == epoch && s->servo_pending;
                portEXIT_CRITICAL(&s->lock);
                const bool stopped=s->motor &&
                    app_motor_control_read_manual(s->motor,&s->motor_state)==APP_MOTOR_CONTROL_OK &&
                    !s->motor_state.enabled && !s->motor_state.moving;
                if (current && stopped) (void)peripheral_core_servo_test(&s->core, now);
            }
            const uint32_t before_samples = s->core.value.body_imu.samples;
            const app_peripheral_state_t before_body = s->core.value.body_imu.state;
            const app_peripheral_state_t before_pressure=s->core.value.bmp;
            const uint32_t before_pressure_samples=s->core.value.samples;
            peripheral_core_poll(&s->core, now);
            if(s->core.value.bmp!=before_pressure || (s->core.value.samples!=before_pressure_samples &&
                s->core.value.samples%100U==0)) {
                const app_peripherals_snapshot_t *p=&s->core.value;
                ESP_LOGI("airboat_periph","pressure state=%u fault=%u err=%d api=%d samples=%lu age_us=%llu retries=%u recoveries=%lu rejected_pa=%.3f rejected_c=%.3f pa=%.3f c=%.3f height_valid=%u",
                    p->bmp,p->pressure_fault,p->bmp_error,p->bmp_api_error,(unsigned long)p->samples,
                    (unsigned long long)(p->sampled_us && now>=p->sampled_us ? now-p->sampled_us : 0),
                    s->core.pressure_retry_count,(unsigned long)p->pressure_recoveries,
                    (double)p->rejected_pressure_pa,(double)p->rejected_temperature_c,
                    (double)p->pressure_pa,(double)p->temperature_c,p->altitude_valid);
            }
            const app_body_imu_diagnostic_t *body = &s->core.value.body_imu;
            if (body->valid && body->samples != before_samples &&
                (body->samples == 1 || body->samples % 20 == 0)) {
                ESP_LOGI("airboat_periph", "body-imu n=%lu a_g=%.3f,%.3f,%.3f w_dps=%.2f,%.2f,%.2f",
                    (unsigned long)body->samples,
                    body->accel_g[0], body->accel_g[1], body->accel_g[2],
                    body->gyro_dps[0], body->gyro_dps[1], body->gyro_dps[2]);
            }
            if (body->state != before_body && body->state == APP_PERIPHERAL_ERROR)
                ESP_LOGW("airboat_periph", "body-imu read failed err=%d api=%d", body->error, body->api_error);
            if (servo_pending || s->core.value.servo != before) {
                ESP_LOGI("airboat_periph", "servo=%u off=%u stage=%s err=%d",
                    s->core.value.servo, s->core.value.pca_outputs_off,
                    s->core.pca_stage, s->core.value.pca_error);
            }
        }
        portENTER_CRITICAL(&s->lock);
        const bool head_pending=s->head_pending;
        const int head_target=s->head_target_deg;
        portEXIT_CRITICAL(&s->lock);
        if (head_pending && s->motor) {
            const bool stopped=app_motor_control_read_manual(s->motor,&s->motor_state)==APP_MOTOR_CONTROL_OK &&
                !s->motor_state.enabled && !s->motor_state.moving;
            bool outputs_zero=stopped;
            for (unsigned i=0;i<3;++i) outputs_zero=outputs_zero &&
                !s->motor_state.applied_motor[i].input_a_permille && !s->motor_state.applied_motor[i].input_b_permille;
            if(outputs_zero && s->core.value.servo==APP_SERVO_HOLDING)
                peripheral_core_cancel_servo(&s->core);
            if (outputs_zero && s->core.value.pca_outputs_off &&
                peripheral_core_head(&s->core,head_target,now)) {
                portENTER_CRITICAL(&s->lock);
                s->core.servo_hold=s->head_follow;
                s->head_pending=false;
                s->head_settle_us=now+1500000U;
                portEXIT_CRITICAL(&s->lock);
            } else if (now-s->head_requested_us>2000000U) {
                portENTER_CRITICAL(&s->lock);
                s->head_pending=false;
                s->published.head_pending=false;
                portEXIT_CRITICAL(&s->lock);
                s->core.value.servo=APP_SERVO_FAILED;
            }
        }
        portENTER_CRITICAL(&s->lock);
        if (s->request_epoch == epoch) {
            s->published = s->core.value;
            if (s->head_manual && !s->head_pending && s->head_target_deg==0 && s->head_settle_us &&
                now>=s->head_settle_us &&
                ((s->core.value.servo==APP_SERVO_COMPLETE && s->core.value.pca_outputs_off) ||
                 (s->core.value.servo==APP_SERVO_HOLDING && s->head_follow))) s->head_manual=false;
            s->published.head_manual=s->head_manual;
            s->published.head_pending=s->head_pending;
            s->published.head_target_deg=s->head_target_deg;
            s->head_settled=s->head_follow && !s->head_pending && s->head_settle_us &&
                now>=s->head_settle_us && s->core.value.servo==APP_SERVO_HOLDING;
            s->published.head_follow=s->head_follow;s->published.head_settled=s->head_settled;
            if (servo_pending) s->servo_pending = false;
        }
        portEXIT_CRITICAL(&s->lock);
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}
void app_peripherals_bind_motor(app_peripherals_handle_t s,app_motor_control_handle_t motor)
{
    if (!s) return;
    portENTER_CRITICAL(&s->lock);
    if (!s->motor) s->motor=motor;
    portEXIT_CRITICAL(&s->lock);
}

static bool request_head(app_peripherals_handle_t s,int degrees,bool follow)
{
    if (!s || !s->motor || degrees < -15 || degrees > 15) return false;
    portENTER_CRITICAL(&s->lock);
    const bool ready=s->requested && !s->head_pending && s->published.pca==APP_PERIPHERAL_READY &&
        (s->published.pca_outputs_off || s->published.servo==APP_SERVO_HOLDING) &&
        s->published.servo!=APP_SERVO_RUNNING;
    if (ready) {
        s->head_manual=s->head_pending=true;
        s->head_follow=follow;s->head_settled=false;
        s->head_target_deg=(int16_t)degrees;
        s->head_requested_us=(uint64_t)esp_timer_get_time();
        s->head_settle_us=0;
        s->published.head_manual=s->published.head_pending=true;
        s->published.head_follow=follow;s->published.head_settled=false;
        s->published.head_target_deg=(int16_t)degrees;
    }
    portEXIT_CRITICAL(&s->lock);
    if (ready) (void)app_motor_control_post(s->motor,APP_MOTOR_CONTROL_ACTION_DISARM);
    return ready;
}
bool app_peripherals_request_head(app_peripherals_handle_t s,int degrees)
{return request_head(s,degrees,false);}
bool app_peripherals_request_follow_head(app_peripherals_handle_t s,int degrees)
{return request_head(s,degrees,true);}

void app_peripherals_cancel_head(app_peripherals_handle_t s)
{
    if (!s) return;
    portENTER_CRITICAL(&s->lock);
    s->servo_pending=false;
    s->head_pending=false;
    s->head_cancel=true;
    s->head_follow=s->head_settled=false;
    s->published.head_follow=s->published.head_settled=false;
    s->published.head_pending=false;
    portEXIT_CRITICAL(&s->lock);
}
esp_err_t app_peripherals_start(app_peripherals_handle_t *out)
{
    if (!out) return ESP_ERR_INVALID_ARG;
    *out = NULL;
    struct app_peripherals *s = calloc(1, sizeof(*s));
    if (!s) return ESP_ERR_NO_MEM;
    s->lock = (portMUX_TYPE)portMUX_INITIALIZER_UNLOCKED;
    /* Startup only, before UI/camera acquisition. Never reapply slot GPIO levels
     * from a tool request: GPIO14 becomes camera D4 while preview is running. */
    s->bus = bsp_subboard_get_i2c_bus();
    if (!s->bus) {
        esp_err_t error = bsp_subboard_init();
        if (error != ESP_OK) { free(s); return error; }
        s->bus = bsp_subboard_get_i2c_bus();
    }
    if (!s->bus) { free(s); return ESP_ERR_INVALID_STATE; }
    peripheral_io_t io = {.context = s, .probe = probe, .read = read_register,
        .write = write_register, .delay_us = delay_us, .check_current = discovery_current};
    peripheral_core_init(&s->core, &io);
    if (xTaskCreate(sample_task, "airboat_periph", 4096, s, PERIPHERAL_TASK_PRIORITY, NULL) != pdPASS) {
        free(s); return ESP_ERR_NO_MEM;
    }
    *out = s;
    return ESP_OK;
}
void app_peripherals_request(app_peripherals_handle_t s, bool start)
{
    if (!s) return;
    portENTER_CRITICAL(&s->lock);
    if (s->requested==start) { portEXIT_CRITICAL(&s->lock); return; }
    s->requested = start; ++s->request_epoch;
    s->servo_pending = false;
    s->head_pending=false;
    s->head_settle_us=0U;
    s->head_follow=s->head_settled=false;
    s->published.head_follow=s->published.head_settled=false;
    s->published.active = start; s->published.valid = false;
    s->published.body_imu.valid = false;
    if (start) s->published = (app_peripherals_snapshot_t) {.active = true,
        .head_manual=s->head_manual,.head_target_deg=s->head_target_deg};
    portEXIT_CRITICAL(&s->lock);
}
bool app_peripherals_request_servo_test(app_peripherals_handle_t s)
{
    if (!s) return false;
    portENTER_CRITICAL(&s->lock);
    app_motor_control_handle_t motor=s->motor;
    const bool candidate=s->requested && !s->servo_pending && !s->published.head_manual &&
        !s->published.head_pending && motor && s->published.pca == APP_PERIPHERAL_READY &&
        s->published.pca_outputs_off && s->published.servo != APP_SERVO_RUNNING &&
        s->published.servo != APP_SERVO_FAILED;
    portEXIT_CRITICAL(&s->lock);
    if (!candidate) return false;
    app_motor_control_manual_snapshot_t motor_state;
    if (app_motor_control_read_manual(motor,&motor_state)!=APP_MOTOR_CONTROL_OK ||
        motor_state.enabled || motor_state.moving) return false;
    portENTER_CRITICAL(&s->lock);
    const bool allowed=s->requested && s->motor==motor && !s->servo_pending &&
        !s->published.head_manual && !s->published.head_pending &&
        s->published.pca==APP_PERIPHERAL_READY && s->published.pca_outputs_off &&
        s->published.servo!=APP_SERVO_RUNNING && s->published.servo!=APP_SERVO_FAILED;
    if (allowed) {
        s->servo_pending=true;
        s->head_manual=true;
        s->head_target_deg=0;
        s->head_settle_us=(uint64_t)esp_timer_get_time()+SERVO_BENCH_SETTLE_US;
        s->published.head_manual=true;
    }
    portEXIT_CRITICAL(&s->lock);
    return allowed;
}
esp_err_t app_peripherals_read(app_peripherals_handle_t s, app_peripherals_snapshot_t *out)
{
    if (!s || !out) return ESP_ERR_INVALID_ARG;
    portENTER_CRITICAL(&s->lock);
    *out = s->published;
    portEXIT_CRITICAL(&s->lock);
    const uint64_t now = (uint64_t)esp_timer_get_time();
    if (!out->active || !out->sampled_us || now < out->sampled_us ||
        now - out->sampled_us >= PERIPHERAL_FRESH_US) out->valid = out->altitude_valid = false;
    if (!out->active || !out->body_imu.sampled_us || now < out->body_imu.sampled_us ||
        now - out->body_imu.sampled_us >= BODY_IMU_FRESH_US) out->body_imu.valid = false;
    return ESP_OK;
}
