/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 *
 * iOS / One UI 스타일 팔레트. 성진님이 고른 기준(2026-12-05):
 * 그룹 배경 #F2F2F7 위의 둥근 흰 카드 + 시그니처 블루 #007AFF.
 * 다크는 iOS 다크(#000 / #1C1C1E / #0A84FF)를 따른다.
 */
#pragma once

#include <stdint.h>

typedef struct
{
  uint16_t bg;          /* 그룹 배경 */
  uint16_t card;        /* 카드 */
  uint16_t card2;       /* 카드 안의 한 단계 낮은 면 */
  uint16_t chip;        /* 칩 배경(비활성) */
  uint16_t text;        /* 본문 */
  uint16_t text2;       /* 보조 */
  uint16_t text3;       /* 흐린 글자 */
  uint16_t accent;      /* 시그니처 블루 */
  uint16_t accent_dim;  /* 블루 계열 흐린 면 */
  uint16_t on_accent;   /* 블루 위 글자 */
  uint16_t line;        /* 구분선 */
  uint16_t track;       /* 게이지 바탕 */
  uint16_t green;
  uint16_t orange;
  uint16_t red;
  uint16_t shadow;
  uint8_t  dark;
} mr_theme_t;

extern const mr_theme_t mr_theme_light;
extern const mr_theme_t mr_theme_dark;

const mr_theme_t *mr_theme(int dark);
