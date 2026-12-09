/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * Decoder front end: sampling task, PSRAM arena, result ring and the
 * per-mode DSP chain (CW, RTTY, PSK31, SSTV, FT8, FT4, WSPR, JS8, Olivia).
 *
 * The display is never touched from here; the UI copies a snapshot.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "dsp/dsp.h"

#ifdef __cplusplus
extern "C" {
#endif

/* decode_set_mode() indices (fixed order kept from the first decoder build) */
enum {
    DECODE_MODE_CW = 0,
    DECODE_MODE_RTTY,
    DECODE_MODE_FT4,
    DECODE_MODE_FT8,
    DECODE_MODE_SSTV,
    DECODE_MODE_PSK31,
    DECODE_MODE_WSPR,
    DECODE_MODE_JS8,
    DECODE_MODE_OLIVIA,
    DECODE_MODE_COUNT
};

void decode_start(void);
void decode_stop(void);
bool decode_poll(uint32_t now);
void decode_cycle_mode(void);
void decode_cycle_gpio(int dir);
void decode_set_gpio(int pin);
void decode_set_mode(int idx);

bool        decode_running(void);
const char *decode_mode_str(void);
int         decode_gpio(void);
int         decode_level(void);
int         decode_slot_progress(void);   /* 0..100, 슬롯 모드 */
int         decode_slot_left_ms(void);
int         decode_mode_period_ms(void);
int         decode_mode(void);
uint32_t    decode_mode_qrg(int mode);   /* 모드 대표 호출 주파수(Hz) */
const char *decode_text(void);
int         decode_text_lines(void);
void        decode_text_line(int idx, char *out, int cap);

/* SSTV 화면 (SSTV_W x SSTV_H, 8비트 밝기) */
const uint8_t *decode_image(int *w, int *h, int *filled);

/* ---- 결과 리스트 (FT8 / FT4 / WSPR / JS8) ---- */
bool decode_mode_is_list(void);
int  decode_result_count(void);
bool decode_result_get(int idx, dsp_result_t *out);
int  decode_result_selected(void);
void decode_result_select(int idx);
void decode_result_move(int dir);

/* ---- 상세 화면 ---- */
bool decode_detail_open(void);
void decode_open_detail(void);
void decode_detail_close(void);
int  decode_detail_action(void);      /* 0 = 저장, 1 = 삭제, 2 = 닫기 */
void decode_detail_move(int dir);
bool decode_detail_do(void);          /* true = 화면 유지 */

/* 거리/방위 (설정 좌표 기준) */
bool decode_grid_distance(const char *grid, int *km, int *bearing);

/* ---- Decode Settings (NVS 에 저장) ---- */
void decode_opts_load(void);
bool decode_auto_wifi_off(void);
void decode_set_auto_wifi_off(bool on);
bool decode_autosave(void);
void decode_set_autosave(bool on);

/* 디코딩 결과를 /flash/decode/ 에 저장 (.txt / .png). */
bool        decode_save_now(void);
const char *decode_last_saved(void);

#ifdef __cplusplus
}
#endif
