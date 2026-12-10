/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * Files (/flash file manager) screens.
 */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

void files_open(int mode);           /* 0 browse, 1 rename, 2 delete */
void files_redraw(void);
void files_move(int d);
void files_press(void);
void files_back(void);
void files_confirm_move(int d);
void files_confirm_ok(void);
void files_open_keypad(int kind);    /* 0 new folder, 1 rename */
void files_apply_name(const char *name);
const char *files_dir(void);
void files_view_open(const char *path);
void files_view_draw(void);
void files_view_move(int d);
void files_view_back(void);

/* .lua 선택 시트: 실행 / 언어팩 / 뒤로 */
void files_lua_open(const char *path);
void files_lua_move(int d);
void files_lua_ok(void);
void files_lua_back(void);
void files_lua_redraw(void);

#ifdef __cplusplus
}
#endif
