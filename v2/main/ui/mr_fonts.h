/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 *
 * 미리 구워 둔 4bpp 안티에일리어스 글리프. tools/mkfont.py가 mr_fonts.c를 만든다.
 * 펌웨어에는 폰트 래스터라이저가 없으므로, 쓸 수 있는 글자는 모두 플래시에
 * 마스크로 들어간다. 서체는 Liberation Sans (SIL OFL 1.1).
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct
{
  uint16_t off;                 /* mr_font_t.bits 안의 바이트 오프셋 */
  uint8_t  w;                   /* 마스크 폭(px) */
  uint8_t  h;                   /* 마스크 높이(px) */
  int8_t   bx;                  /* 펜 원점에서 마스크 좌측까지 */
  int8_t   by;                  /* 베이스라인에서 마스크 상단까지(위가 음수) */
  uint8_t  adv;                 /* 진행 폭(px) */
} mr_glyph_t;

typedef struct
{
  uint8_t  ascent;              /* 베이스라인 위 높이(px) */
  uint16_t nglyph;
  uint8_t  first;               /* 보통 32(' ') */
  const mr_glyph_t *glyph;
  const uint8_t    *bits;       /* 4bpp, 한 바이트에 2픽셀 */
} mr_font_t;

extern const mr_font_t mr_font_tiny;    /* 8px  – 상태바·미세 정보 */
extern const mr_font_t mr_font_small;   /* 10px – 부가 정보 */
extern const mr_font_t mr_font_label;   /* 8px bold – 칩 상단 라벨 */
extern const mr_font_t mr_font_body;    /* 12px – 본문 */
extern const mr_font_t mr_font_bodyb;   /* 12px bold */
extern const mr_font_t mr_font_title;   /* 15px bold – 시트 제목 */
extern const mr_font_t mr_font_digit;   /* 30px bold – 주파수 */

extern const uint16_t mr_font_extra[];
extern const unsigned mr_font_extra_count;

#ifdef __cplusplus
}
#endif
