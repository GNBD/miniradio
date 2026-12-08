# SPDX-License-Identifier: MIT
# Lua 5.4.7 — MIT. 수정 없이 그대로 컴파일한다.
set(LUA_SRCS
  lapi lauxlib lbaselib lcode lcorolib lctype ldebug ldo ldump lfunc
  lgc llex lmathlib lmem lobject lopcodes lparser lstate lstring
  lstrlib ltable ltablib ltm lundump lutf8lib lvm lzio)

idf_component_register(SRCS ${LUA_SRCS}
                       INCLUDE_DIRS ".")
