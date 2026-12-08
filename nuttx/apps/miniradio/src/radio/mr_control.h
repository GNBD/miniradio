/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 *
 * 값 지정형 설정 API. UI의 순환(mr_cycle_*)과 같은 칩 호출을 하지만,
 * "이 값으로 맞춰라"라고 절대값을 받는다. Lua 애드온의 mr.set_* 이 여기로 온다.
 * 모든 값은 범위를 넘으면 잘라내고, 칩이 없으면 모델 값만 바꾼다.
 */
#pragma once

#include <stdint.h>
#include <stdbool.h>

#include "mr_radio.h"

#ifdef __cplusplus
extern "C" {
#endif

bool mr_radio_is_open(void);

void mr_set_volume(int v);            /* 0..63 */
void mr_set_band(int idx);            /* 0..13 */
void mr_set_mode(int mode);           /* mr_mode_t */
void mr_set_step_index(int idx);      /* 모드 클래스의 스텝 표 인덱스 */
void mr_set_bw_index(int idx);
void mr_set_bfo(int hz);              /* -5000..5000 */
void mr_set_agc(int idx);             /* -1 = AUTO, 0..26 */
void mr_set_avc(int db);              /* 12..90 */
void mr_set_softmute(int db);         /* 0..63 */
void mr_set_mute(bool on);
void mr_set_deemph(bool us75);
void mr_set_stereo(bool stereo);      /* false = 강제 모노 */
void mr_set_rds(bool on);
void mr_set_squelch(bool on);
void mr_set_brightness(int pct);      /* 10..100 */
void mr_set_theme(int dark);

/* 모드에 맞는 스텝·대역폭 표 크기 */
uint8_t mr_step_count(void);
uint8_t mr_bw_count(void);

#ifdef __cplusplus
}
#endif
