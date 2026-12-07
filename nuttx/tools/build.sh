#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 GNBD
#
# miniradio for NuttX 빌드 스크립트.
#
#   ./tools/build.sh            # 준비 + 설정 + 빌드
#   ./tools/build.sh --clean    # 작업 트리를 지우고 처음부터
#   ./tools/build.sh --check    # 툴체인으로 컴파일 검사만 (NuttX 빌드 없이)
#
# 준비물 (WSL2/Ubuntu 기준):
#   sudo apt install build-essential git python3 python3-pip kconfig-frontends
#   export PATH=$HOME/esp/xtensa-esp32s3-elf/bin:$PATH     # xtensa-esp32s3-elf-
#
# NuttX는 저장소에 포함하지 않는다. 이 스크립트가 WORK 디렉터리에 받아서
# boards/xtensa/esp32s3/ats-mini 와 apps/miniradio 를 끼워 넣는다.

set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"                 # nuttx/ 디렉터리
WORK="${WORK:-$HOME/miniradio-nuttx}"
NUTTX_REF="${NUTTX_REF:-master}"               # 재현하려면 커밋/태그를 고정
APPS_REF="${APPS_REF:-master}"
JOBS="${JOBS:-$(nproc)}"

NUTTX="$WORK/nuttx"
APPS="$WORK/apps"

say() { printf '\033[1;34m==>\033[0m %s\n' "$*"; }
die() { printf '\033[1;31m!!\033[0m %s\n' "$*" >&2; exit 1; }

need() { command -v "$1" >/dev/null 2>&1 || die "'$1'이(가) 없습니다. 준비물을 확인하세요."; }

# ---------------------------------------------------------------------------
# 0. 컴파일 검사 모드
# ---------------------------------------------------------------------------

check_only=0
if [ "${1:-}" = "--check" ]; then
  check_only=1
fi

if [ "${1:-}" = "--clean" ]; then
  say "작업 트리 삭제: $WORK"
  rm -rf "$WORK"
fi

need git
need python3
need xtensa-esp32s3-elf-gcc

# ---------------------------------------------------------------------------
# 1. NuttX / apps 받기
# ---------------------------------------------------------------------------

mkdir -p "$WORK"

if [ ! -d "$NUTTX/.git" ]; then
  say "NuttX 받는 중 ($NUTTX_REF)"
  git clone --depth 1 --branch "$NUTTX_REF" https://github.com/apache/nuttx.git "$NUTTX" \
    || die "NuttX 클론 실패. NUTTX_REF를 확인하세요."
fi

if [ ! -d "$APPS/.git" ]; then
  say "nuttx-apps 받는 중 ($APPS_REF)"
  git clone --depth 1 --branch "$APPS_REF" https://github.com/apache/nuttx-apps.git "$APPS" \
    || die "nuttx-apps 클론 실패."
fi

# esp-hal-3rdparty는 NuttX가 처음 빌드할 때 자동으로 받는다(별도 작업 없음).

# ---------------------------------------------------------------------------
# 2. 보드/앱 끼워 넣기
# ---------------------------------------------------------------------------

say "보드 포트 복사: boards/xtensa/esp32s3/ats-mini"
mkdir -p "$NUTTX/boards/xtensa/esp32s3"
rm -rf "$NUTTX/boards/xtensa/esp32s3/ats-mini"
cp -a "$ROOT/boards/xtensa/esp32s3/ats-mini" \
      "$NUTTX/boards/xtensa/esp32s3/ats-mini"

say "애플리케이션 복사: apps/miniradio"
rm -rf "$APPS/miniradio"
cp -a "$ROOT/apps/miniradio" "$APPS/miniradio"

say "boards/Kconfig 패치"
python3 "$HERE/patch_nuttx.py" "$NUTTX/boards/Kconfig"

# ---------------------------------------------------------------------------
# 3. 컴파일 검사 (--check)
# ---------------------------------------------------------------------------

if [ "$check_only" = "1" ]; then
  say "컴파일 검사만 수행 (NuttX 전체 빌드 없이)"
  WORK="$WORK" NUTTX="$NUTTX" APPS="$APPS" "$HERE/check-target.sh"
  exit $?
fi

# ---------------------------------------------------------------------------
# 4. 설정 + 빌드
# ---------------------------------------------------------------------------

need make
command -v kconfig-conf >/dev/null 2>&1 || \
  echo "   (경고) kconfig-conf가 없으면 configure가 실패합니다: sudo apt install kconfig-frontends"

say "설정: ats-mini:radio"
cd "$NUTTX"
./tools/configure.sh ats-mini:radio

say "빌드 (-j$JOBS)"
make -j"$JOBS"

say "완료: $NUTTX/nuttx.bin ($(stat -c %s "$NUTTX/nuttx.bin") bytes)"
echo
echo "플래싱(부팅 로더를 덮어씁니다, 먼저 백업!):"
echo "  ./tools/flash.sh /dev/ttyUSB0"
