#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 GNBD
#
# UI 시뮬레이터 빌드 + 스크린샷 생성.
#
#   ./tools/sim/build.sh
#
# 같은 UI/그래픽/라디오 모델/Lua 엔진 소스를 PC에서 돌려 320x170 화면을
# PPM으로 떠 두고, Pillow가 있으면 docs/screenshots/*.png 로 변환한다.
# 호스트 C 컴파일러(gcc 또는 clang)와 pthread가 필요하다.

set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
CC="${CC:-cc}"
OUT="${OUT:-$HERE/sim}"

INC=(
  -I"$HERE/include"
  -I"$ROOT/apps/miniradio/include"
  -I"$ROOT/apps/miniradio/src"
  -I"$ROOT/apps/miniradio/src/ui"
  -I"$ROOT/apps/miniradio/src/radio"
  -I"$ROOT/apps/miniradio/src/drv"
  -I"$ROOT/apps/miniradio/src/fs"
  -I"$ROOT/apps/miniradio/src/addon"
  -I"$ROOT/apps/miniradio/lua"
  -I"$ROOT/boards/xtensa/esp32s3/ats-mini/include"
)

LUA_SRCS="lapi lauxlib lbaselib lcode lcorolib lctype ldebug ldo ldump lfunc
          lgc llex lmathlib lmem lobject lopcodes lparser lstate lstring
          lstrlib ltable ltablib ltm lundump lutf8lib lvm lzio"

SRC=(
  "$ROOT/apps/miniradio/src/ui/mr_gfx.c"
  "$ROOT/apps/miniradio/src/ui/mr_theme.c"
  "$ROOT/apps/miniradio/src/ui/mr_fonts.c"
  "$ROOT/apps/miniradio/src/ui/mr_ui.c"
  "$ROOT/apps/miniradio/src/ui/mr_draw.c"
  "$ROOT/apps/miniradio/src/radio/mr_radio.c"
  "$ROOT/apps/miniradio/src/radio/mr_control.c"
  "$ROOT/apps/miniradio/src/radio/mr_store.c"
  "$ROOT/apps/miniradio/src/fs/mr_fs.c"
  "$ROOT/apps/miniradio/src/fs/mr_put.c"
  "$ROOT/apps/miniradio/src/addon/mr_lua.c"
  "$ROOT/apps/miniradio/src/addon/mr_addon.c"
  "$HERE/sim_main.c"
)

for f in $LUA_SRCS; do
  SRC+=("$ROOT/apps/miniradio/lua/$f.c")
done

"$CC" -std=gnu11 -D_GNU_SOURCE -DMR_SIM -O1 -g -Wall -Wextra \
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
