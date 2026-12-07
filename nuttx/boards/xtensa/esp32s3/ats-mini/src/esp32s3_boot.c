/****************************************************************************
 * boards/xtensa/esp32s3/ats-mini/src/esp32s3_boot.c
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 ****************************************************************************/

#include <nuttx/config.h>

#include <arch/board/board.h>

#include "ats_mini.h"

void esp32s3_board_initialize(void)
{
  /* 최소 부팅 단계에서는 아무것도 건드리지 않는다.
   * 패널·전원 계통은 board_late_initialize()에서 올린다.
   */
}

#ifdef CONFIG_BOARD_LATE_INITIALIZE
void board_late_initialize(void)
{
  ats_mini_bringup();
}
#endif
