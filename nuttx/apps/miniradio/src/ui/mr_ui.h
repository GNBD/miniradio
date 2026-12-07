/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 *
 * 화면 상태와 입력. UI는 로터리 엔코더 하나로만 조작한다.
 *   회전  = 주파수/선택 이동
 *   짧게  = 선택·포커스 이동, 조정 시작/확정
 *   길게  = 뒤로 / 휠 메뉴
 */
#pragma once

#include <stdint.h>
#include <stdbool.h>

#include "mr_radio.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum
{
  VIEW_MAIN = 0,
  VIEW_MENU,
  VIEW_LIST,
  VIEW_SCAN,
  VIEW_ABOUT,
  VIEW_SLEEP
} mr_view_t;

typedef enum
{
  FOCUS_NONE = 0,
  FOCUS_BAND,
  FOCUS_MODE,
  FOCUS_BW,
  FOCUS_STEP,
  FOCUS_VOL,
  FOCUS_COUNT
} mr_focus_t;

typedef enum
{
  LIST_BAND = 0,
  LIST_PRESET
} mr_list_t;

#define MR_MENU_PAGES 5
#define MR_MENU_ROWS  6
#define MR_LIST_ROWS  4

typedef struct
{
  mr_view_t view;
  mr_view_t prev_view;

  uint8_t   focus;          /* FOCUS_* – 상단 빠른 설정 칩 */
  bool      adjust;         /* 조정 중이면 회전이 값을 바꾼다 */

  uint8_t   page;           /* 휠 메뉴 페이지 */
  int8_t    row;            /* 페이지 안에서 선택된 줄 */
  int16_t   slide;          /* 페이지 전환 애니메이션 오프셋(px, 0=정지) */
  int8_t    slide_dir;
  uint32_t  slide_t;

  uint8_t   list;           /* mr_list_t */
  int16_t   list_sel;
  int16_t   list_top;

  bool      stereo;
  bool      rds_on;

  char      toast[24];
  uint32_t  toast_until;

  uint8_t   batt_pct;
  uint16_t  batt_mv;
  bool      charging;

  mr_rsq_t  rsq;
  uint32_t  rsq_at;

  char      ps[9];
  char      rds_rt[65];

  uint32_t  now;
  uint32_t  clock_sec;
} mr_ui_t;

extern mr_ui_t mr_ui;

void mr_ui_init(void);
void mr_ui_encoder(int32_t delta);
void mr_ui_click(void);
void mr_ui_longpress(void);
void mr_ui_tick(uint32_t now_ms);
void mr_ui_invalidate(void);
void mr_ui_render(void);
void mr_ui_toast(const char *fmt, ...);
bool mr_ui_scanning(void);

/* 메뉴 문자열 (mr_ui.c) */
uint8_t mr_ui_page_rows(uint8_t page);
const char *mr_ui_page_title(uint8_t page);
const char *mr_ui_row_label(uint8_t page, uint8_t row);
const char *mr_ui_row_value_str(uint8_t page, uint8_t row);

/* 그리기 (mr_draw.c) */
void mr_draw_all(void);
void mr_draw_boot(const char *line1, const char *line2, int progress);

/* 화면 전체를 패널로 보낸다(부팅 화면 등) */
void mr_ui_flush_all(void);

uint32_t mr_millis(void);

/* 시계 문자열 */
void mr_ui_clock_text(char *buf, size_t len);

#ifdef __cplusplus
}
#endif
