/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 *
 * miniradio for NuttX — 시작점.
 *
 * 부팅 순서:
 *   1. 패널 초기화 + 백라이트
 *   2. 설정 로드(없으면 기본값)
 *   3. SI4732 전원 인가와 I²C 연결
 *   4. 엔코더/버튼 폴링 루프 (2 ms 간격)
 *
 * 표시는 더티 사각형만 패널로 보내고, 라디오 튜닝은 40 ms 단위로 합쳐
 * 보내 엔코더를 빠르게 돌려도 I²C가 밀리지 않게 한다.
 */
#include <nuttx/config.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "ats_lcd.h"
#include "ats_input.h"
#include <arch/board/ats_mini_board.h>
#include "mr_draw.h"
#include "mr_gfx.h"
#include "mr_radio.h"
#include "mr_store.h"
#include "mr_ui.h"

uint32_t mr_millis(void);

static void boot_screen(const char *l1, const char *l2, int progress)
{
  mr_draw_boot(l1, l2, progress);
  mr_ui_flush_all();
}

int miniradio_main(int argc, char *argv[])
{
  ats_input_ev_t ev;
  uint32_t now;

  (void)argc;
  (void)argv;

  ats_lcd_init();
  mr_ui_init();

  ats_mini_backlight(50);
  boot_screen("miniradio", "NuttX on ESP32-S3", 5);
  usleep(120000);

  if (!mr_store_load())
    {
      mr_settings_defaults();
    }

  ats_mini_backlight(mr_cfg.brightness);
  boot_screen("miniradio", "SI4732 tuning...", 45);

  if (!mr_radio_open())
    {
      boot_screen("SI4732", "not responding - check I2C", 100);
      usleep(900000);
    }
  else
    {
      boot_screen("miniradio", mr_band_name(), 100);
      usleep(250000);
    }

  ats_input_init();
  mr_gfx_dirty_all();

  for (;;)
    {
      now = mr_millis();

      ats_input_poll(&ev, now);

      if (ev.delta != 0)
        {
          mr_ui_encoder(ev.delta);
        }

      if (ev.click)
        {
          mr_ui_click();
        }

      if (ev.longpress)
        {
          mr_ui_longpress();
        }

      mr_ui_tick(now);

      usleep(2000);
    }

  return 0;
}
