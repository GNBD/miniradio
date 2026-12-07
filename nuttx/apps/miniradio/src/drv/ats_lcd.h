/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 *
 * ST7789 (320x170, 8080 병렬 8비트) — ATS-Mini 패널.
 *
 * NuttX에는 esp32s3용 i80(RGB가 아닌 8080) LCD 드라이버가 없어서, GPIO를
 * 직접 두드리는 방식으로 최소한만 구현했다. 픽셀당 OUT 레지스터 2회 +
 * WR 스트로브 2회이므로 320x170 전체 화면도 수십 ms 안에 끝난다.
 * 8080 버스는 클럭이 없고 WR 상승 에지에서 데이터를 잡으므로, 그리기
 * 도중 선점되어 지연이 생겨도 화면이 깨지지 않는다.
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void ats_lcd_init(void);
void ats_lcd_fill(uint16_t color);
void ats_lcd_flush(int x, int y, int w, int h, const uint16_t *px, int stride);

#ifdef __cplusplus
}
#endif
