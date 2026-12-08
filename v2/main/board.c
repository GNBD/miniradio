/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 *
 * 보드 서비스 구현 (ESP-IDF).
 *   - 전원/앰프/뮤트/백라이트 GPIO·LEDC
 *   - 배터리 ADC (ADC1_CH3, 1:1 분압)
 *   - 엔코더 원시 핀 읽기 (PCNT 드라이버가 우선 사용)
 *   - 설정 블롭 NVS 저장 ("settings" 파티션)
 *   - Lua Root용 GPIO/I2C 접근
 */
#include <string.h>
#include <stdbool.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_check.h"
#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "esp_rom_sys.h"

#include "board.h"
#include "i2c_bus.h"

static const char *TAG = "board";

/* ---- 전원 ---- */

void ats_mini_radio_power(bool on)
{
    gpio_set_level(ATS_PIN_RADIO_EN, on ? 1 : 0);
    if (on) {
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

void ats_mini_si_reset(void)
{
    gpio_set_level(ATS_PIN_SI4732_RESET, 0);
    esp_rom_delay_us(10000);
    gpio_set_level(ATS_PIN_SI4732_RESET, 1);
    esp_rom_delay_us(10000);
}

void ats_mini_amp_enable(bool on)
{
    gpio_set_level(ATS_PIN_AMP_EN, on ? 1 : 0);
}

void ats_mini_audio_mute(bool mute)
{
    gpio_set_level(ATS_PIN_AUDIO_MUTE, mute ? 1 : 0);
}

void ats_mini_power_off(void)
{
    ats_mini_audio_mute(true);
    ats_mini_backlight(0);
    ats_mini_amp_enable(false);
    ats_mini_radio_power(false);
}

/* ---- 백라이트 (LEDC PWM 20 kHz) ---- */

#define BL_LEDC_CH   LEDC_CHANNEL_0
#define BL_LEDC_TIM  LEDC_TIMER_0

void ats_mini_backlight(uint8_t percent)
{
    if (percent > 100) {
        percent = 100;
    }
    uint32_t duty = (uint32_t)((255u * percent) / 100u);
    ledc_set_duty(LEDC_LOW_SPEED_MODE, BL_LEDC_CH, duty);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, BL_LEDC_CH);
}

static void backlight_init(void)
{
    ledc_timer_config_t t = {
        .speed_mode      = LEDC_LOW_SPEED_MODE,
        .duty_resolution = LEDC_TIMER_8_BIT,
        .timer_num       = BL_LEDC_TIM,
        .freq_hz         = 20000,
        .clk_cfg         = LEDC_AUTO_CLK,
    };
    ledc_timer_config(&t);

    ledc_channel_config_t c = {
        .gpio_num   = ATS_PIN_LCD_BL,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel    = BL_LEDC_CH,
        .timer_sel  = BL_LEDC_TIM,
        .duty       = 0,
        .hpoint     = 0,
    };
    ledc_channel_config(&c);
}

/* ---- 배터리 ---- */

static adc_oneshot_unit_handle_t s_adc;
static adc_cali_handle_t s_cali;
static bool s_cali_ok;

static void battery_init(void)
{
    adc_oneshot_unit_init_cfg_t u = { .unit_id = ADC_UNIT_1 };
    if (adc_oneshot_new_unit(&u, &s_adc) != ESP_OK) {
        s_adc = NULL;
        return;
    }

    adc_oneshot_chan_cfg_t c = {
        .atten    = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    adc_oneshot_config_channel(s_adc, ADC_CHANNEL_3, &c);

    adc_cali_curve_fitting_config_t cal = {
        .unit_id  = ADC_UNIT_1,
        .chan     = ADC_CHANNEL_3,
        .atten    = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    s_cali_ok = (adc_cali_create_scheme_curve_fitting(&cal, &s_cali) == ESP_OK);
}

int ats_mini_battery_mv(void)
{
    if (s_adc == NULL) {
        return 0;
    }

    int raw = 0;
    if (adc_oneshot_read(s_adc, ADC_CHANNEL_3, &raw) != ESP_OK) {
        return 0;
    }

    int mv;
    if (s_cali_ok) {
        if (adc_cali_raw_to_voltage(s_cali, raw, &mv) != ESP_OK) {
            return 0;
        }
    } else {
        mv = (raw * 3100) / 4095;   /* 12 dB atten 대략치 */
    }

    /* 1:1 분압 (원본 miniradio와 같은 계수) */
    return mv * 2;
}

/* ---- 엔코더 원시 핀 ---- */

uint8_t ats_mini_enc_pins(void)
{
    uint8_t v = 0;

    if (gpio_get_level(ATS_PIN_ENC_A)) v |= 0x01;
    if (gpio_get_level(ATS_PIN_ENC_B)) v |= 0x02;
    if (!gpio_get_level(ATS_PIN_ENC_SW)) v |= 0x04;  /* active low + 풀업 */
    return v;
}

/* ---- 초기화 ---- */

esp_err_t board_init(void)
{
    gpio_config_t out = {
        .pin_bit_mask = (1ULL << ATS_PIN_RADIO_EN) |
                        (1ULL << ATS_PIN_AMP_EN) |
                        (1ULL << ATS_PIN_AUDIO_MUTE) |
                        (1ULL << ATS_PIN_SI4732_RESET),
        .mode         = GPIO_MODE_OUTPUT,
        .pull_up_en   = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&out), TAG, "power gpio");

    gpio_set_level(ATS_PIN_RADIO_EN, 0);
    gpio_set_level(ATS_PIN_AMP_EN, 0);
    gpio_set_level(ATS_PIN_AUDIO_MUTE, 1);
    gpio_set_level(ATS_PIN_SI4732_RESET, 1);

    gpio_config_t enc = {
        .pin_bit_mask = (1ULL << ATS_PIN_ENC_A) |
                        (1ULL << ATS_PIN_ENC_B) |
                        (1ULL << ATS_PIN_ENC_SW),
        .mode         = GPIO_MODE_INPUT,
        .pull_up_en   = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&enc), TAG, "encoder gpio");

    backlight_init();
    battery_init();

    ESP_LOGI(TAG, "board ready");
    return ESP_OK;
}

/* ---- 설정 저장 (NVS, "settings" 파티션) ---- */

#define NV_PART "settings"
#define NV_NS   "mr"
#define NV_KEY  "blob"

static bool s_nv_ready;
static nvs_handle_t s_nv;

static bool nv_ready(void)
{
    if (s_nv_ready) {
        return true;
    }

    esp_err_t err = nvs_flash_init_partition(NV_PART);
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "NVS erase (%s)", esp_err_to_name(err));
        nvs_flash_erase_partition(NV_PART);
        err = nvs_flash_init_partition(NV_PART);
    }
    if (err != ESP_OK) {
        return false;
    }

    if (nvs_open_from_partition(NV_PART, NV_NS, NVS_READWRITE, &s_nv) != ESP_OK) {
        return false;
    }

    s_nv_ready = true;
    return true;
}

int ats_mini_nv_read(void *buf, size_t len)
{
    size_t got = len;

    if (!nv_ready()) {
        return -1;
    }

    if (nvs_get_blob(s_nv, NV_KEY, buf, &got) != ESP_OK || got != len) {
        return -1;
    }

    return 0;
}

int ats_mini_nv_write(const void *buf, size_t len)
{
    if (!nv_ready()) {
        return -1;
    }

    if (nvs_set_blob(s_nv, NV_KEY, buf, len) != ESP_OK) {
        return -1;
    }

    return nvs_commit(s_nv) == ESP_OK ? 0 : -1;
}

/* ---- Lua Root: GPIO ---- */

static bool pin_usable(int pin)
{
    return pin >= 0 && pin <= 48;
}

int ats_mini_gpio_config(int pin, int mode)
{
    if (!pin_usable(pin)) {
        return -1;
    }

    gpio_config_t c = {
        .pin_bit_mask = 1ULL << pin,
        .mode         = (mode == ATS_GPIO_OUT) ? GPIO_MODE_OUTPUT : GPIO_MODE_INPUT,
        .pull_up_en   = (mode == ATS_GPIO_PULLUP) ? GPIO_PULLUP_ENABLE
                                                  : GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };

    return gpio_config(&c) == ESP_OK ? 0 : -1;
}

int ats_mini_gpio_read_pin(int pin)
{
    if (!pin_usable(pin)) {
        return -1;
    }

    return gpio_get_level(pin);
}

int ats_mini_gpio_write_pin(int pin, int value)
{
    if (!pin_usable(pin)) {
        return -1;
    }

    return gpio_set_level(pin, value ? 1 : 0) == ESP_OK ? 0 : -1;
}

/* ---- Lua Root: I2C ---- */

int ats_mini_i2c_xfer(uint8_t addr, const void *wr, size_t wrlen,
                      void *rd, size_t rdlen)
{
    return i2c_bus_xfer(addr, wr, wrlen, rd, rdlen);
}
