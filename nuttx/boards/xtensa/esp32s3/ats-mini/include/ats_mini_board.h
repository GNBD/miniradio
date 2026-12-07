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

#ifdef __cplusplus
}
#endif
