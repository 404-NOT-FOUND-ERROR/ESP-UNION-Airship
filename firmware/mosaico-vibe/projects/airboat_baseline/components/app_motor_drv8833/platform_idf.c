// SPDX-License-Identifier: Apache-2.0
#include "drv8833_hal.h"

#include <stdlib.h>
#include "bsp/power.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_log.h"
#include "soc/soc_caps.h"

/* BSP reserves timer0/channel0 (haptics) and timer1/channel1 (3.3V ramp). */
#define MOTOR_TIMER LEDC_TIMER_2
#define MOTOR_FIRST_CHANNEL LEDC_CHANNEL_2
#define MOTOR_MODE LEDC_LOW_SPEED_MODE
#define PWM_FULL_SCALE 1023U
_Static_assert(SOC_LEDC_CHANNEL_NUM >= 2U + APP_MOTOR_DRV8833_INPUT_COUNT,
               "Three motors require six LEDC channels after the two BSP channels");

typedef struct {
    bool gpio_claimed;
    bool channel_ready[APP_MOTOR_DRV8833_INPUT_COUNT];
} platform_t;

static int pin(unsigned input)
{
    static const int pins[APP_MOTOR_DRV8833_INPUT_COUNT] = {
        APP_MOTOR_DRV8833_GPIO_A, APP_MOTOR_DRV8833_GPIO_B,
        APP_MOTOR_DRV8833_M2_GPIO_A, APP_MOTOR_DRV8833_M2_GPIO_B,
        APP_MOTOR_DRV8833_M3_GPIO_A, APP_MOTOR_DRV8833_M3_GPIO_B,
    };
    return pins[input];
}

static bool hold_gpio_low(unsigned input)
{
    const gpio_num_t gpio = (gpio_num_t)pin(input);
    bool ok = gpio_reset_pin(gpio) == ESP_OK;
    if (gpio_set_level(gpio, 0) != ESP_OK) ok = false;
    if (gpio_set_direction(gpio, GPIO_MODE_OUTPUT) != ESP_OK) ok = false;
    return ok;
}

static bool stop(void *context)
{
    platform_t *s = context;
    if (!s->gpio_claimed) return true;
    bool ok = true;
    for (unsigned i = 0; i < APP_MOTOR_DRV8833_INPUT_COUNT; ++i) {
        if (s->channel_ready[i]) {
            if (ledc_stop(MOTOR_MODE, MOTOR_FIRST_CHANNEL + i, 0) == ESP_OK) continue;
            s->channel_ready[i] = false;
            ok = false;
        }
        if (!hold_gpio_low(i)) ok = false;
    }
    return ok;
}

static bool open(void *context)
{
    platform_t *s = context;
    s->gpio_claimed = true;
    for (unsigned i = 0; i < APP_MOTOR_DRV8833_INPUT_COUNT; ++i) {
        s->channel_ready[i] = false;
        if (!hold_gpio_low(i)) return false;
    }
    if (bsp_power_set_vcc_3v3(true) != ESP_OK) return false;
    const ledc_timer_config_t timer = {
        .speed_mode = MOTOR_MODE, .duty_resolution = LEDC_TIMER_10_BIT,
        .timer_num = MOTOR_TIMER, .freq_hz = APP_MOTOR_DRV8833_PWM_HZ,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    if (ledc_timer_config(&timer) != ESP_OK) return false;
    for (unsigned i = 0; i < APP_MOTOR_DRV8833_INPUT_COUNT; ++i) {
        const ledc_channel_config_t channel = {
            .gpio_num = pin(i), .speed_mode = MOTOR_MODE,
            .channel = MOTOR_FIRST_CHANNEL + i, .timer_sel = MOTOR_TIMER,
            .intr_type = LEDC_INTR_DISABLE, .duty = 0, .hpoint = 0,
        };
        /* Mark before configure: a failed API can have partial effects. */
        s->channel_ready[i] = true;
        if (ledc_channel_config(&channel) != ESP_OK) return false;
    }
    ESP_LOGI("airboat_drv8833", "bench initialized: M1=46/47 M2=11/10 M3=38/5 timer2 ch2..7 10000Hz 10bit");
    return true;
}

static bool write_input(void *context, unsigned input, uint16_t permille)
{
    platform_t *s = context;
    if (input >= APP_MOTOR_DRV8833_INPUT_COUNT || !s->channel_ready[input]) return false;
    const ledc_channel_t channel = MOTOR_FIRST_CHANNEL + input;
    if (!permille) return ledc_stop(MOTOR_MODE, channel, 0) == ESP_OK;
    const uint32_t duty = ((uint32_t)permille * PWM_FULL_SCALE + 500U) / 1000U;
    /* Single owner; plain duty/update avoids installing a second fade service. */
    return ledc_set_duty(MOTOR_MODE, channel, duty) == ESP_OK &&
        ledc_update_duty(MOTOR_MODE, channel) == ESP_OK;
}

bool drv8833_platform_create(drv8833_hal_t *hal)
{
    platform_t *s = calloc(1, sizeof(*s));
    if (!s) return false;
    *hal = (drv8833_hal_t) { .context = s, .open = open, .write = write_input,
        .stop = stop, .destroy = free };
    return true;
}
