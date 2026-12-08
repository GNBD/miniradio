/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 *
 * NuttX 애플리케이션이 보는 보드 서비스. 구현은 보드 포트
 * (boards/xtensa/esp32s3/ats-mini/src/ats_mini_board.c)가 제공하고,
 * 시뮬레이터(tools/sim)는 같은 이름을 가짜로 채운다.
 */
#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 전원 계통 */
void ats_mini_radio_power(bool on);     /* SI4732 LDO */
void ats_mini_si_reset(void);           /* RESET 핀 로우 펄스 */
void ats_mini_amp_enable(bool on);      /* NS4160 */
void ats_mini_audio_mute(bool mute);    /* 1 = 음소거 */
void ats_mini_backlight(uint8_t percent);
void ats_mini_power_off(void);

/* 배터리: 분압 보정된 mV (0 = 측정 불가) */
int  ats_mini_battery_mv(void);

/* 엔코더 원시 핀 (QE 드라이버를 못 쓸 때 소프트웨어 디코드용)
 * bit0 = A, bit1 = B, bit2 = 버튼(1 = 눌림) */
uint8_t ats_mini_enc_pins(void);

/* 설정 저장: 플래시의 작은 키-값 영역(MTD config) */
int  ats_mini_nv_read(void *buf, size_t len);
int  ats_mini_nv_write(const void *buf, size_t len);

/* /flash 파일시스템이 쓰는 1 MiB 플래시 파티션 (/dev/smart0 로 등록) */
int  ats_mini_fs_init(void);

/* Lua 애드온의 Root 전용 GPIO·I²C 접근. 보드가 핀 가드를 갖지 않고,
 * 허용 여부는 애플리케이션(mr_lua.c)이 판단한다. 반환값 <0 은 errno. */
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
