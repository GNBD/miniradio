/****************************************************************************
 * boards/xtensa/esp32s3/ats-mini/include/board.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 *
 * ATS-Mini: ESP32-S3 N16R8 (40 MHz 수정, 16 MB 플래시, 8 MB OPI PSRAM).
 ****************************************************************************/

#ifndef __BOARDS_XTENSA_ESP32S3_ATS_MINI_INCLUDE_BOARD_H
#define __BOARDS_XTENSA_ESP32S3_ATS_MINI_INCLUDE_BOARD_H

#define BOARD_XTAL_FREQUENCY    40000000

#ifdef CONFIG_ESP32S3_DEFAULT_CPU_FREQ_MHZ
#  define BOARD_CLOCK_FREQUENCY (CONFIG_ESP32S3_DEFAULT_CPU_FREQ_MHZ * 1000000)
#else
#  define BOARD_CLOCK_FREQUENCY 160000000
#endif

/* 사용자 LED 없음. 상태는 LCD에만 표시한다. */

#define BOARD_NLEDS 0

#define BOARD_NGPIOOUT 0
#define BOARD_NGPIOIN  0
#define BOARD_NGPIOINT 0

#endif /* __BOARDS_XTENSA_ESP32S3_ATS_MINI_INCLUDE_BOARD_H */
