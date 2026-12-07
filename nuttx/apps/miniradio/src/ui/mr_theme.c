/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 *
 * iOS / One UI 스타일 팔레트. 성진님이 고른 기준(2026-12-05):
 * 그룹 배경 #F2F2F7 위의 둥근 흰 카드 + 시그니처 블루 #007AFF.
 * 다크는 iOS 다크(#000 / #1C1C1E / #0A84FF)를 따른다.
 * 값은 미리 계산한 RGB565 상수이며 주석의 #RRGGBB가 원본이다.
 */
#include "mr_theme.h"

const mr_theme_t mr_theme_light =
{
  .bg         = 0xF79E,   /* #F2F2F7 */
  .card       = 0xFFFF,   /* #FFFFFF */
  .card2      = 0xF7BF,   /* #F7F7FA */
  .chip       = 0xE73D,   /* #E5E5EA */
  .text       = 0x18E3,   /* #1C1C1E */
  .text2      = 0x8C72,   /* #8E8E93 */
  .text3      = 0xC639,   /* #C7C7CC */
  .accent     = 0x03DF,   /* #007AFF */
  .accent_dim = 0xDF5F,   /* #DCEBFF */
  .on_accent  = 0xFFFF,
  .line       = 0xE73D,   /* #E5E5EA */
  .track      = 0xE73D,
  .green      = 0x362B,   /* #34C759 */
  .orange     = 0xFCA0,   /* #FF9500 */
  .red        = 0xF9C6,   /* #FF3B30 */
  .shadow     = 0x0000,
  .dark       = 0,
};

const mr_theme_t mr_theme_dark =
{
  .bg         = 0x0000,   /* #000000 */
  .card       = 0x18E3,   /* #1C1C1E */
  .card2      = 0x2965,   /* #2C2C2E */
  .chip       = 0x2965,   /* #2C2C2E */
  .text       = 0xFFFF,
  .text2      = 0x8C72,   /* #8E8E93 */
  .text3      = 0x630C,   /* #636366 */
  .accent     = 0x0C3F,   /* #0A84FF */
  .accent_dim = 0x0949,   /* #0A2B4A */
  .on_accent  = 0xFFFF,
  .line       = 0x39C7,   /* #38383A */
  .track      = 0x39C7,
  .green      = 0x362B,
  .orange     = 0xFCA0,
  .red        = 0xF9C6,
  .shadow     = 0x0000,
  .dark       = 1,
};

const mr_theme_t *mr_theme(int dark)
{
  return dark ? &mr_theme_dark : &mr_theme_light;
}
