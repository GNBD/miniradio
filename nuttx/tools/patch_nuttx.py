#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 GNBD
"""
NuttX 트리에 ATS-Mini 보드를 끼워 넣는다.

`boards/Kconfig`는 보드 목록을 손으로 나열하는 파일이라, 보드 디렉터리를
복사하는 것만으로는 빌드 설정에 나타나지 않는다. 이 스크립트는 세 곳을
멱등하게 고친다:

  1) config ARCH_BOARD_ATS_MINI 블록 (보드 선택 항목)
  2) ARCH_BOARD choice 안의 default "ats-mini" if ...
  3) if ARCH_BOARD_ATS_MINI / source ... 블록

이미 들어가 있으면 아무 것도 하지 않는다.
"""
import os
import re
import sys

MARK = "ARCH_BOARD_ATS_MINI"

CONFIG_BLOCK = """config ARCH_BOARD_ATS_MINI
\tbool "ATS-Mini (ESP32-S3 + SI4732 pocket radio)"
\tdepends on ARCH_CHIP_ESP32S3WROOM1N16R8 || ARCH_CHIP_ESP32S3WROOM1N8R8 || ARCH_CHIP_ESP32S3CUSTOM
\t---help---
\t\tATS-Mini: ESP32-S3-WROOM-1 N16R8, ST7789 320x170 8-bit parallel LCD,
\t\tSI4732-A10 receiver and an EC11 rotary encoder.

"""

DEFAULT_LINE = '\tdefault "ats-mini"                    if ARCH_BOARD_ATS_MINI\n'

SOURCE_BLOCK = """if ARCH_BOARD_ATS_MINI
source "boards/xtensa/esp32s3/ats-mini/Kconfig"
endif
"""


def patch(path: str) -> bool:
    with open(path, "r", encoding="utf-8") as f:
        text = f.read()

    if MARK in text:
        print("patch_nuttx: already present")
        return True

    # 1) config block just before the ESP32-S3 devkit entry
    idx = text.find("config ARCH_BOARD_ESP32S3_DEVKIT")
    if idx < 0:
        print("patch_nuttx: cannot find an ESP32-S3 board block", file=sys.stderr)
        return False
    text = text[:idx] + CONFIG_BLOCK + text[idx:]

    # 2) default line inside the board-name choice
    m = re.search(r'^\tdefault "esp32s3-devkit"[^\n]*\n', text, re.M)
    if not m:
        print("patch_nuttx: cannot find the board-name choice", file=sys.stderr)
        return False
    text = text[:m.end()] + DEFAULT_LINE + text[m.end():]

    # 3) source block, right after the devkit source
    m = re.search(
        r'^if ARCH_BOARD_ESP32S3_DEVKIT\n'
        r'source "boards/xtensa/esp32s3/esp32s3-devkit/Kconfig"\n'
        r'endif\n',
        text, re.M)
    if not m:
        print("patch_nuttx: cannot find the devkit Kconfig source",
              file=sys.stderr)
        return False
    text = text[:m.end()] + SOURCE_BLOCK + text[m.end():]

    with open(path, "w", encoding="utf-8") as f:
        f.write(text)

    print("patch_nuttx: boards/Kconfig updated")
    return True


if __name__ == "__main__":
    if len(sys.argv) != 2:
        print("usage: patch_nuttx.py <nuttx-top>/boards/Kconfig",
              file=sys.stderr)
        sys.exit(2)
    path = sys.argv[1]
    if not os.path.isfile(path):
        print(f"patch_nuttx: no such file: {path}", file=sys.stderr)
        sys.exit(2)
    sys.exit(0 if patch(path) else 1)
