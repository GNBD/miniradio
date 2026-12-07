/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 *
 * 미니 그래픽 엔진 — 320x170 RGB565 프레임버퍼에 직접 그린다.
 * NuttX에도 시뮬레이터에도 같은 코드가 들어가도록 OS 의존성이 없다.
 *
 * 좌표는 모두 픽셀, 색은 RGB565. 모든 그리기 함수는 화면 밖을 잘라낸다.
 * 더티 사각형은 그리기 함수가 스스로 넓히고, 표시 드라이버가 그 부분만
 * 패널로 보낸다.
 */
#pragma once

#include <stdint.h>
#include "mr_fonts.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MR_W 320
#define MR_H 170

/* ---- 색 ---- */

#define MR_RGB(r, g, b) \
  ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | (((b) & 0xF8) >> 3)))

uint16_t mr_rgb(uint8_t r, uint8_t g, uint8_t b);
uint16_t mr_blend(uint16_t dst, uint16_t src, uint8_t alpha);
uint16_t mr_mix(uint16_t a, uint16_t b, uint8_t t);
uint16_t mr_scale(uint16_t c, uint16_t num, uint16_t den);

/* ---- 수명 ---- */

void  mr_gfx_init(uint16_t *fb);
void  mr_gfx_clear(uint16_t c);

/* 더티 영역: 그린 곳만 패널로 보낸다 */
void  mr_gfx_dirty_all(void);
int   mr_gfx_take_dirty(int *x, int *y, int *w, int *h);
void  mr_gfx_dirty(int x, int y, int w, int h);

/* 그리기 클리핑 (슬라이드 애니메이션용). clip_off()로 해제. */
void  mr_gfx_clip(int x, int y, int w, int h);
void  mr_gfx_clip_off(void);

/* ---- 기본 도형 ---- */

void mr_pixel(int x, int y, uint16_t c);
void mr_fill(int x, int y, int w, int h, uint16_t c);
void mr_fill_a(int x, int y, int w, int h, uint16_t c, uint8_t alpha);
void mr_fill_round(int x, int y, int w, int h, int r, uint16_t c);
void mr_fill_round_a(int x, int y, int w, int h, int r, uint16_t c,
                     uint8_t alpha);
void mr_stroke_round(int x, int y, int w, int h, int r, uint16_t c);
void mr_grad_v(int x, int y, int w, int h, uint16_t top, uint16_t bot);
void mr_grad_h(int x, int y, int w, int h, uint16_t left, uint16_t right);
void mr_hline(int x, int y, int w, uint16_t c);
void mr_vline(int x, int y, int h, uint16_t c);
void mr_line(int x0, int y0, int x1, int y1, uint16_t c);
void mr_circle(int cx, int cy, int r, uint16_t c);
void mr_fill_circle(int cx, int cy, int r, uint16_t c);
void mr_shadow(int x, int y, int w, int h, int r, uint8_t alpha);

/* ---- 글자 ---- */

int  mr_text_w(const mr_font_t *f, const char *s);
int  mr_text_h(const mr_font_t *f);
void mr_text(int x, int y, const mr_font_t *f, const char *s, uint16_t c);
void mr_text_a(int x, int y, const mr_font_t *f, const char *s, uint16_t c,
               uint8_t alpha);
void mr_text_c(int cx, int y, const mr_font_t *f, const char *s, uint16_t c);
void mr_text_r(int rx, int y, const mr_font_t *f, const char *s, uint16_t c);
void mr_text_rc(int rx, int y, const mr_font_t *f, const char *s, uint16_t c);

/* ---- 아이콘 (모두 1px 선/채움, 색 지정) ---- */

void mr_icon_battery(int x, int y, int w, int h, int percent, uint16_t c);
void mr_icon_signal(int x, int y, int h, int level, uint16_t c);
void mr_icon_speaker(int x, int y, int muted, uint16_t c);
void mr_icon_chevron_r(int x, int y, uint16_t c);
void mr_icon_chevron_l(int x, int y, uint16_t c);
void mr_icon_chevron_d(int x, int y, uint16_t c);
void mr_icon_dot(int cx, int cy, int r, uint16_t c);
void mr_icon_check(int x, int y, uint16_t c);
void mr_icon_antenna(int x, int y, int level, uint16_t c);

#ifdef __cplusplus
}
#endif
