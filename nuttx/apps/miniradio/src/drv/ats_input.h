/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 *
 * EC11 엔코더 + 푸시 버튼. NuttX QE 드라이버(/dev/qe0)가 있으면 그 카운트를,
 * 없으면 GPIO를 1 ms 간격으로 폴링해 4배 디코드한다. 디텐트당 4엣지.
 */
#pragma once

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define INPUT_LONG_MS 550

typedef struct
{
  int32_t delta;        /* 이번 폴링의 디텐트 수 */
  bool    click;        /* 짧게 눌렀다 뗌 */
  bool    longpress;    /* 길게 누름(유지 중 한 번) */
  bool    down;         /* 지금 눌린 상태 */
} ats_input_ev_t;

void ats_input_init(void);
void ats_input_poll(ats_input_ev_t *ev, uint32_t now_ms);

#ifdef __cplusplus
}
#endif
