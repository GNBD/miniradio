/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * UI shell: 5x2 category grid, card style category pages, 3x2 quick
 * popup, rounded level sliders and the small non-blocking animation engine.
 *
 * This source file is licensed under the MIT License.
 */
#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "ui.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 설정 애니메이션 (Display > Animations). 기본 켜짐. */
extern bool s_anim_on;

/* --- 부팅 전환: 스플래시 -> 메인 화면 --- */
void ui_boot_reveal(void);

/* --- 메뉴 셸 --- */
void shell_open(void);                 /* 5x2 카테고리 그리드 */
void shell_open_cat(int cat);          /* 카테고리 페이지로 바로 */
void shell_move(int d);                /* 엔코더 회전 */
void shell_press(bool long_press);     /* 버튼: 짧게=선택, 길게=뒤로 */
void shell_draw(void);                 /* 전체 그리기 (즉시) */
void shell_redraw(void);               /* 전체 그리기 (즉시) */
void shell_return(void);               /* 하위 화면에서 카테고리로 복귀 */
int  shell_cat(void);                  /* 열려 있는 카테고리 */
int  shell_level(void);                /* 0=그리드, 1=카테고리 */

/* --- 퀵 팝업 (3x2) --- */
void quick_open(void);
void quick_move(int d);
void quick_press(bool long_press);
void quick_draw(void);

/* --- 레벨 슬라이더 --- */
void slider_volume_draw(const ui_state_t *s);
void slider_bright_draw(void);

/* --- 애니메이션 엔진: 메인 루프에서 매 틱 호출 --- */
void anim_begin(int kind);
void anim_tick(uint32_t now);
bool anim_busy(void);
void anim_cancel(void);

enum { ANIM_NONE = 0, ANIM_FORWARD, ANIM_BACK, ANIM_POPUP };

#ifdef __cplusplus
}
#endif
