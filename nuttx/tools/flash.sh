#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 GNBD
#
# NuttX 이미지를 ATS-Mini에 플래싱한다.
#
#   ./tools/flash.sh /dev/ttyUSB0 [nuttx.bin]
#
# 주의: NuttX는 ESP-IDF 부트로더 없이 nuttx.bin을 플래시 0x0에 직접 굽는다.
#       그러면 기존 ESP-IDF 파티션/듀얼부트(DBFM)가 사라진다. 반드시
#       16 MB 전체를 먼저 백업하고, 되돌릴 때 그 파일을 쓰면 된다.
#
#       읽기:  python3 -m esptool --chip esp32s3 -p /dev/ttyUSB0 read_flash 0 0x1000000 backup-16mb.bin
#       복원:  python3 -m esptool --chip esp32s3 -p /dev/ttyUSB0 write_flash 0 backup-16mb.bin
#
#       시큐어 부트/플래시 암호화/eFuse는 쓰지 않는다.

set -euo pipefail

PORT="${1:-}"
BIN="${2:-${WORK:-$HOME/miniradio-nuttx}/nuttx/nuttx.bin}"
BAUD="${BAUD:-460800}"

if [ -z "$PORT" ]; then
  echo "사용법: $0 <시리얼포트> [nuttx.bin]" >&2
  exit 2
fi

if [ ! -f "$BIN" ]; then
  echo "이미지가 없습니다: $BIN" >&2
  echo "먼저 ./tools/build.sh 를 실행하세요." >&2
  exit 2
fi

cat <<'EOF'
--------------------------------------------------------------------
 이 작업은 기기의 부트로더/파티션을 NuttX 이미지로 바꿉니다.
 ESP-IDF 기반 miniradio/DBFM으로 되돌리려면 전체 플래시 백업이 필요합니다.
 백업 없이 진행하시겠습니까? (yes 입력)
--------------------------------------------------------------------
EOF

read -r answer
if [ "$answer" != "yes" ]; then
  echo "취소했습니다."
  exit 1
fi

# defconfig(ESP32S3_FLASH_MODE_DIO / FLASH_FREQ_40M)와 같은 값으로 굽는다.
python3 -m esptool --chip esp32s3 -p "$PORT" -b "$BAUD" \
  write_flash --flash_mode dio --flash_freq 40m --flash_size 16MB \
  0x0 "$BIN"

echo "완료. 부팅 로그는 같은 포트의 115200 baud 시리얼에서 볼 수 있습니다."
echo "  예: python3 -m serial.tools.miniterm $PORT 115200"
