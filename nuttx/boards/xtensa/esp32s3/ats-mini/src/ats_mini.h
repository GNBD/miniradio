/****************************************************************************
 * boards/xtensa/esp32s3/ats-mini/src/ats_mini.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 ****************************************************************************/

#ifndef __BOARDS_XTENSA_ESP32S3_ATS_MINI_SRC_ATS_MINI_H
#define __BOARDS_XTENSA_ESP32S3_ATS_MINI_SRC_ATS_MINI_H

#include <nuttx/config.h>

int ats_mini_bringup(void);

/* 앱(ats_mini_board.h)에 노출하는 서비스 구현 */
void ats_mini_lcd_pins_init(void);
int  ats_mini_nv_init(void);

#endif /* __BOARDS_XTENSA_ESP32S3_ATS_MINI_SRC_ATS_MINI_H */
