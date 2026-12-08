#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 GNBD
#
# miniradio v2 PC 시뮬레이터: UI/그래픽/라디오 모델/Lua/키보드를 호스트에서
# 그대로 돌려 320x170 화면을 PPM으로 뽑고, mr.* API 자기검사를 실행한다.
#
#   ./tools/sim/build.sh
#
# 호스트 C 컴파일러가 필요하다. 없으면 zig cc를 쓴다(CC 환경변수로 지정 가능).

set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
ZIG="${ZIG:-/workspace/tools/zig/zig}"
CC="${CC:-$ZIG cc}"
OUT="${OUT:-$HERE/sim}"

export ZIG_GLOBAL_CACHE_DIR="${ZIG_GLOBAL_CACHE_DIR:-/workspace/tmp/zigcache}"
export ZIG_LOCAL_CACHE_DIR="${ZIG_LOCAL_CACHE_DIR:-/workspace/tmp/zigcache-local}"

INC=(
  -I"$ROOT/main"
  -I"$ROOT/main/ui"
  -I"$ROOT/main/radio"
  -I"$ROOT/main/drv"
  -I"$ROOT/main/fs"
  -I"$ROOT/main/addon"
  -I"$ROOT/main/net"
  -I"$ROOT/components/lua"
)

LUA_SRCS="lapi lauxlib lbaselib lcode lcorolib lctype ldebug ldo ldump lfunc
          lgc llex lmathlib lmem lobject lopcodes lparser lstate lstring
          lstrlib ltable ltablib ltm lundump lutf8lib lvm lzio"

SRC=(
  "$ROOT/main/ui/mr_gfx.c"
  "$ROOT/main/ui/mr_theme.c"
  "$ROOT/main/ui/mr_fonts.c"
  "$ROOT/main/ui/mr_ui.c"
  "$ROOT/main/ui/mr_draw.c"
  "$ROOT/main/ui/mr_keyboard.c"
  "$ROOT/main/radio/mr_radio.c"
  "$ROOT/main/radio/mr_control.c"
  "$ROOT/main/radio/mr_store.c"
  "$ROOT/main/fs/mr_fs.c"
  "$ROOT/main/fs/mr_put.c"
  "$ROOT/main/addon/mr_lua.c"
  "$ROOT/main/addon/mr_addon.c"
  "$HERE/sim_main.c"
  "$HERE/sim_stubs.c"
)

for f in $LUA_SRCS; do
  SRC+=("$ROOT/components/lua/$f.c")
done

$CC -std=gnu11 -D_GNU_SOURCE -DMR_SIM -O1 -g -Wall -Wextra \
    -Wno-unused-parameter -Wno-sign-compare \
    "${INC[@]}" -o "$OUT" "${SRC[@]}" -lm -lpthread

echo "built: $OUT"
cd "$HERE"
rm -rf ./flash ./*.ppm
"$OUT"

if python3 -c "import PIL" 2>/dev/null; then
  python3 "$HERE/make_ppm.py"
else
  echo "Pillow가 없어 PPM으로 남깁니다: $HERE/*.ppm"
fi
