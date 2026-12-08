/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 *
 * ATS-Mini (ESP32-S3 N16R8 + SI4732 + ST7789 8080) 보드 서비스.
 * 핀 맵은 miniradio `main/board.h`와 esp32-si4732 하드웨어 문서를 따른다.
 * 애플리케이션 코드는 이 헤더 하나만 보고, 실제 구현은 board.c가 맡는다.
 */
#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- 전원 계통 ---- */

#define ATS_PIN_RADIO_EN      15   /* 1 = SI4732 LDO */
#define ATS_PIN_AMP_EN        10   /* 1 = NS4160 앰프 */
#define ATS_PIN_AUDIO_MUTE     3   /* 1 = 음소거 */
#define ATS_PIN_VBAT_ADC       4   /* 배터리 전압 (ADC1_CH3) */

/* ---- SI4732 (I2C0) ---- */

#define ATS_PIN_I2C_SCL       17
#define ATS_PIN_I2C_SDA       18
#define ATS_PIN_SI4732_RESET  16   /* active low */
#define ATS_I2C_ADDR          0x11

/* ---- ST7789 (8080 병렬 8비트, 170x320 패널을 눕혀 320x170) ---- */

#define ATS_PIN_LCD_RST        5
#define ATS_PIN_LCD_CS         6
#define ATS_PIN_LCD_DC         7
#define ATS_PIN_LCD_WR         8
#define ATS_PIN_LCD_RD         9
#define ATS_PIN_LCD_BL        38

#define ATS_PIN_LCD_D0        39
#define ATS_PIN_LCD_D1        40
#define ATS_PIN_LCD_D2        41
#define ATS_PIN_LCD_D3        42
#define ATS_PIN_LCD_D4        45
#define ATS_PIN_LCD_D5        46
#define ATS_PIN_LCD_D6        47
#define ATS_PIN_LCD_D7        48

#define ATS_LCD_WIDTH        320
#define ATS_LCD_HEIGHT       170
#define ATS_LCD_GAP_X          0
#define ATS_LCD_GAP_Y         35

/* ---- EC11 엔코더 ---- */

#define ATS_PIN_ENC_A          2
#define ATS_PIN_ENC_B          1
#define ATS_PIN_ENC_SW        21   /* active low, 내부 풀업 */

/* ---- 서비스 ---- */

#ifndef MR_SIM
#include "esp_err.h"
esp_err_t board_init(void);
#endif

void ats_mini_radio_power(bool on);
void ats_mini_si_reset(void);
void ats_mini_amp_enable(bool on);
void ats_mini_audio_mute(bool mute);
void ats_mini_backlight(uint8_t percent);
void ats_mini_power_off(void);

int  ats_mini_battery_mv(void);
uint8_t ats_mini_enc_pins(void);

/* 설정 저장: NVS "settings" 파티션의 한 블롭 */
int  ats_mini_nv_read(void *buf, size_t len);
int  ats_mini_nv_write(const void *buf, size_t len);

/* Lua Root API: GPIO / I2C */
#define ATS_GPIO_IN       0
#define ATS_GPIO_OUT      1
#define ATS_GPIO_PULLUP   2

int  ats_mini_gpio_config(int pin, int mode);
int  ats_mini_gpio_read_pin(int pin);
int  ats_mini_gpio_write_pin(int pin, int value);

int  ats_mini_i2c_xfer(uint8_t addr, const void *wr, size_t wrlen,
                       void *rd, size_t rdlen);

#ifdef __cplusplus
}
#endif
