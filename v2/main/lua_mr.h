/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * The `mr` module handed to Lua add-ons (see docs/lua-api.md).
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include "lua.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 새 Lua 상태 + mr API. app=true 면 화면/입력 API 가 열린다. */
lua_State *mr_lua_new(bool app, const char *file, bool root);
const char *mr_lua_exec(lua_State *L, const char *src, size_t len,
                        const char *chunk);
/* 전역 main() 이 있으면 호출. 반환값은 오류 문자열 또는 NULL. */
const char *mr_lua_call_main(lua_State *L);
/* 전역 on_tick() 호출. 오류 시 true. */
bool mr_lua_call_tick(lua_State *L);
const char *mr_lua_error(void);
void mr_lua_close(lua_State *L);

#ifdef __cplusplus
}
#endif
