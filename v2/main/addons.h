/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * Lua add-ons stored as .lua files in /flash/addons
 *
 *   -- @type app | background   (background alias: service)
 *   -- @name <label>
 *   -- @interval <ms>           50..60000, default 250
 *
 * One app (foreground, owns the screen) and up to four background services run
 * at a time. Unknown sources OF F runs only the firmware's own examples, which
 * are recognised by the CRC list in /flash/addons/.trust.
 */
#pragma once

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ADDON_MAX       32
#define ADDON_MAX_BG    4
/* 스크립트는 PSRAM 에 올리므로 크게 잡아도 내부 RAM 을 쓰지 않는다. */
#define ADDON_SCRIPT_MAX (64 * 1024)

typedef struct {
    char     file[40];      /* "signal.lua" */
    char     name[28];
    uint8_t  type;          /* 0 = app, 1 = background */
    uint32_t interval;      /* background tick (ms) */
    uint32_t crc;
    bool     trusted;
} addon_info_t;

/* input codes shared with the Lua poll_input() */
enum {
    ADDON_IN_LEFT = -1,
    ADDON_IN_RIGHT = 1,
    ADDON_IN_CLICK = 2,
    ADDON_IN_LONG = 3,
};

void addons_init(void);
int  addons_scan(addon_info_t *out, int max);
bool addons_unknown_sources(void);
void addons_set_unknown_sources(bool on);
bool addons_root(void);
void addons_set_root(bool on);

bool addons_enabled(const char *file);
void addons_set_enabled(const char *file, bool on);
int  addons_bg_running(void);

/* 파일 관리자/애드온 화면에서 실행 */
bool addons_run_path(const char *path);
bool addons_app_active(void);
bool addons_capture_input(void);
void addons_input(int code);
bool addons_take_input(int *code);
bool addons_wait_input(int *code, uint32_t timeout_ms);
void addons_request_exit(void);
bool addons_exit_requested(void);
bool addons_take_done(void);
void addons_bg_tick(uint32_t now);
void addons_restore_bg(void);
void addons_loading_screen(const char *msg);
void addons_stop_all(void);
const char *addons_last_error(void);

/* mr.toast: 화면 아래 알약 (앱/백그라운드 공용) */
void addons_toast(const char *msg);

#ifdef __cplusplus
}
#endif
