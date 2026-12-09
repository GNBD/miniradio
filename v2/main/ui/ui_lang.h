/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

void lang_open(void);
void lang_redraw(void);
void lang_move(int d);
void lang_press(void);

/* 셋업 마법사: 현재 언어의 인덱스, 진행 표시가 있는 그리드 */
int  lang_index_of_current(void);
void lang_step_draw(int cur, int step, int total);

#ifdef __cplusplus
}
#endif
