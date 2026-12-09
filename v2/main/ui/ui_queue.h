/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * UI request queue.
 *
 * Threads that do not own the display (BLE host, web server, serial console,
 * add-on task) only leave a request here and return. The main loop, which owns
 * the display, drains the queue and does the drawing itself.
 */
#pragma once

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    UI_REQ_NONE = 0,
    UI_REQ_REDRAW_TOP,      /* status bar / header of the current screen */
    UI_REQ_TOAST,           /* arg: -, text: message */
    UI_REQ_FAV_REDRAW,      /* favorites side panel */
    UI_REQ_OPEN_SCREEN,     /* arg: UI_SCREEN_* */
    UI_REQ_FLUSH,           /* flush dirty area only */
    UI_REQ_REDRAW_CURRENT,  /* redraw whatever screen is open */
    UI_REQ_RUN_ADDON,       /* text: "addons/x.lua" — 메인 태스크에서 실행 */
};

enum {
    UI_SCREEN_FILES = 0,
    UI_SCREEN_ADDONS,
    UI_SCREEN_LANG,
    UI_SCREEN_RADIO,
    UI_SCREEN_MENU,
};

void ui_req_init(void);
bool ui_req_push(uint8_t kind, uint8_t arg, const char *text);
int  ui_req_drain(void);
uint32_t ui_req_dropped(void);

#ifdef __cplusplus
}
#endif
