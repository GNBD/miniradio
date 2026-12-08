/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 *
 * Lua 5.4 애드온 엔진. 애드온 하나가 스레드 하나를 갖고, mr.* 모듈로
 * 라디오·화면·입력·파일·(Root일 때) GPIO/I²C를 만진다.
 *
 * 실행형(app)은 화면 전체를 스크립트가 그린다. 백그라운드형(background)은
 * 메인 UI를 그대로 두고 on_tick()만 주기적으로 불린다.
 */
#pragma once

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum
{
  MR_IN_NONE = 0,
  MR_IN_LEFT,
  MR_IN_RIGHT,
  MR_IN_CLICK,
  MR_IN_LONG
} mr_in_ev_t;

#define MR_LUA_MAX_SERVICES 4
#define MR_LUA_NAME_LEN     24

/* ---- 실행형 ---- */

bool mr_lua_app_start(const char *path, const char *name, bool root_ok);
void mr_lua_app_stop(void);
bool mr_lua_app_running(void);
const char *mr_lua_app_name(void);
void mr_lua_app_input(mr_in_ev_t ev);
void mr_lua_app_pump(void);

/* ---- 백그라운드형 ---- */

bool mr_lua_service_start(int slot, const char *path, const char *name,
                          uint32_t interval_ms, bool root_ok);
void mr_lua_service_stop(int slot);
void mr_lua_service_stop_all(void);
bool mr_lua_service_running(int slot);
const char *mr_lua_service_name(int slot);
void mr_lua_services_pump(void);

/* 마지막 오류 메시지 (없으면 빈 문자열) */
const char *mr_lua_last_error(void);

#ifdef __cplusplus
}
#endif
