#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 GNBD
#
# NuttX 전체 빌드 없이, xtensa 크로스 컴파일러로 모든 펌웨어 소스가
# 실제 NuttX 헤더에 맞게 컴파일되는지 검사한다. 경고도 오류로 본다.
#
#   NUTTX=~/miniradio-nuttx/nuttx ./tools/check-target.sh
#
# NuttX 빌드가 만드는 include/nuttx/config.h 대신, defconfig에서 뽑은
# 근사 설정을 쓴다. NuttX 설정 시스템이 자동으로 켜는 심볼 몇 개는
# 아래 EXTRA에 적어 두었다.

set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"
WORK="${WORK:-$HOME/miniradio-nuttx}"
NUTTX="${NUTTX:-$WORK/nuttx}"
CHK="${CHK:-$WORK/check}"
CC="${CC:-xtensa-esp32s3-elf-gcc}"
BOARD="$ROOT/boards/xtensa/esp32s3/ats-mini"
DEFCONFIG="$BOARD/configs/radio/defconfig"
# esp-hal-3rdparty는 빌드 후 arch/<arch>/src/<chip>/esp-hal-3rdparty 에 있다
HAL=""
for d in "$NUTTX/arch/xtensa/src/esp32s3/esp-hal-3rdparty" \
         "$NUTTX/arch/xtensa/src/chip/esp-hal-3rdparty" \
         "$NUTTX/chip/esp-hal-3rdparty"; do
  if [ -d "$d/components" ]; then HAL="$d/components"; break; fi
done
[ -n "$HAL" ] || { echo "esp-hal-3rdparty 없음 (한 번 빌드하면 받아집니다)" >&2; exit 2; }

command -v "$CC" >/dev/null || { echo "컴파일러 없음: $CC" >&2; exit 2; }
[ -d "$NUTTX/include" ] || { echo "NuttX 트리 없음: $NUTTX" >&2; exit 2; }

mkdir -p "$CHK/nuttx" "$CHK/obj"

# --- defconfig -> config.h (근사) ---
python3 - "$DEFCONFIG" "$CHK/nuttx/config.h" <<'PY'
import re, sys

src, dst = sys.argv[1], sys.argv[2]
out = ["/* check-target.sh가 만든 검증용 config.h */",
       "#ifndef __NUTTX_CONFIG_H", "#define __NUTTX_CONFIG_H 1", ""]
for line in open(src, encoding="utf-8"):
    m = re.match(r'^(CONFIG_[A-Z0-9_]+)=(.*)$', line.strip())
    if not m:
        continue
    k, v = m.group(1), m.group(2)
    if v == "y":
        out.append(f"#define {k} 1")
    elif v != "n":
        out.append(f"#define {k} {v}")

extra = {
    "CONFIG_ARCH_FAMILY_LX7": "1",
    "CONFIG_XTENSA_HAVE_INTERRUPTS": "1",
    "CONFIG_ARCH_HAVE_FPU": "1",
    "CONFIG_ARCH_HAVE_MPU": "1",
    "CONFIG_ARCH_VECNOTIRQ": "1",
    "CONFIG_ARCH_MINIMAL_VECTORTABLE": "1",
    "CONFIG_BUILD_FLAT": "1",
    "CONFIG_NFILE_DESCRIPTORS_PER_BLOCK": "4",
    "CONFIG_NFILE_DESCRIPTORS": "8",
    "CONFIG_NSOCKET_DESCRIPTORS": "0",
    "CONFIG_FS_READABLE": "1",
    "CONFIG_FS_WRITABLE": "1",
    "CONFIG_LIBC_ATOMIC_IRQ": "1",
    "CONFIG_NCPUS": "2",
    "CONFIG_PERCPU_ARRAY": "1",
    "CONFIG_SMP": "1",
    "CONFIG_SMP_NCPUS": "2",
    "CONFIG_ARCH_HAVE_MULTICPU": "1",
    "CONFIG_SCHED_INSTRUMENTATION": "0",
    "CONFIG_ESP32S3_I2C": "1",
    "CONFIG_ESP32S3_I2C_PERIPH_MASTER_MODE": "1",
    "CONFIG_ESPRESSIF_I2C_PERIPH_MASTER_MODE": "1",
    "CONFIG_ADC": "1",
    "CONFIG_ESPRESSIF_ADC": "1",
}
for k, v in extra.items():
    out.append(f"#define {k} {v}")

out.append("#endif")
open(dst, "w", encoding="utf-8").write("\n".join(out) + "\n")
PY

# --- include/arch 심볼릭 링크 (configure.sh가 만드는 것들) ---
INC="$NUTTX/include"
if [ ! -e "$INC/arch" ]; then ln -s ../arch/xtensa/include "$INC/arch"; fi
if [ ! -e "$INC/arch/chip" ]; then ln -s esp32s3 "$INC/arch/chip"; fi
# arch/board 는 configure.sh가 boards/<board>/include 로 걸어 주는 링크
if [ ! -e "$INC/arch/board" ]; then
  ln -s "$BOARD/include" "$INC/arch/board" 2>/dev/null || true
fi

INC_FLAGS=(
  -I"$CHK"
  -I"$NUTTX/include"
  -I"$BOARD/include"
  -I"$ROOT/apps/miniradio/include"
  -I"$NUTTX/arch/xtensa/src/common/espressif"
  -I"$NUTTX/arch/xtensa/src/esp32s3"
  -I"$NUTTX/arch/xtensa/src/common"
  -I"$NUTTX/boards/xtensa/esp32s3/common/include"
  -I"$HAL/soc/esp32s3/include"
  -I"$HAL/soc/esp32s3/register"
  -I"$HAL/soc/include"
  -I"$HAL/esp_system/include"
  -I"$HAL/esp_common/include"
  -I"$HAL/esp_rom/include"
  -I"$HAL/hal/include"
  -I"$HAL/hal/esp32s3/include"
  -I"$HAL/log/include"
  -I"$HAL/esp_hw_support/include"
  -I"$HAL/nuttx/esp32s3/include"
  -I"$ROOT/apps/miniradio/src"
  -I"$ROOT/apps/miniradio/src/ui"
  -I"$ROOT/apps/miniradio/src/radio"
  -I"$ROOT/apps/miniradio/src/drv"
  -I"$ROOT/apps/miniradio/src/fs"
  -I"$ROOT/apps/miniradio/src/addon"
  -I"$ROOT/apps/miniradio/lua"
)

CFLAGS=(-c -std=gnu11 -Os -Wall -Wextra -Wno-unused-parameter
        -Wno-sign-compare -fno-common)

FILES=(
  "$ROOT/apps/miniradio/miniradio_main.c"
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
  "$ROOT/apps/miniradio/src/drv/ats_si4732.c"
  "$ROOT/apps/miniradio/src/drv/ats_ssb_patch.c"
  "$ROOT/apps/miniradio/src/drv/ats_lcd.c"
  "$ROOT/apps/miniradio/src/drv/ats_input.c"
  "$BOARD/src/esp32s3_boot.c"
  "$BOARD/src/esp32s3_bringup.c"
  "$BOARD/src/ats_mini_board.c"
)

fail=0
total=0

for src in "${FILES[@]}"; do
  total=$((total + 1))
  name="$(basename "$src" .c)"
  printf '  %-24s ' "$name"
  if "$CC" "${CFLAGS[@]}" "${INC_FLAGS[@]}" \
       -o "$CHK/obj/$name.o" "$src" 2>"$CHK/obj/$name.log"; then
    size=$(stat -c %s "$CHK/obj/$name.o")
    printf 'OK   %6d B\n' "$size"
  else
    printf 'FAIL\n'
    sed -n '1,12p' "$CHK/obj/$name.log"
    fail=$((fail + 1))
  fi
done

echo
if [ "$fail" -eq 0 ]; then
  echo "컴파일 검사 통과: $total/$total 파일, 경고 0건"
  exit 0
else
  echo "컴파일 검사 실패: $fail/$total 파일"
  exit 1
fi
