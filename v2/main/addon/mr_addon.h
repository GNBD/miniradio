/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 *
 * 애드온 목록. /flash/addons 의 .lua 파일을 읽어 헤더(-- @type / @name / @interval)를
 * 해석하고, 실행형은 전체 화면으로 띄우고 백그라운드형은 on_tick()을 돌린다.
 * Unknown sources / Root 권한 판단도 여기서 한다.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "mr_fs.h"
#include "mr_lua.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum
{
  MR_ADDON_APP = 0,
  MR_ADDON_BACKGROUND
} mr_addon_type_t;

#define MR_ADDON_MAX     24
#define MR_ADDON_NAME    24
#define MR_ADDON_FILE    32

typedef struct
{
  char     name[MR_ADDON_NAME];
  char     file[MR_ADDON_FILE];
  uint8_t  type;            /* mr_addon_type_t */
  bool     trusted;
  bool     enabled;         /* 백그라운드형이 켜져 있는가 */
  uint32_t size;
  uint32_t interval;        /* 백그라운드 주기 ms */
  int8_t   slot;            /* 실행 중인 서비스 슬롯, -1 = 없음 */
} mr_addon_t;

int  mr_addon_scan(void);                 /* 목록을 다시 읽고 개수 반환 */
int  mr_addon_count(void);
const mr_addon_t *mr_addon_at(int idx);

/* 부팅 시: 켜져 있던 백그라운드 애드온을 시작한다 */
void mr_addon_boot_services(void);

/* 목록에서 선택했을 때: 실행형이면 실행, 백그라운드형이면 켜기/끄기 */
bool mr_addon_launch(int idx);

/* 실행형이 지금 화면을 점유하고 있는가 */
bool mr_addon_app_active(void);
void mr_addon_app_request_exit(void);
void mr_addon_app_input(mr_in_ev_t ev);
const char *mr_addon_app_title(void);

/* 매 프레임(UI 스레드) */
void mr_addon_tick(uint32_t now_ms);

/* 파일 관리자용: 애드온 이름으로 찾기 */
int  mr_addon_find(const char *file);

#ifdef __cplusplus
}
#endif
