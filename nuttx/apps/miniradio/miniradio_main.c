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
 *   4. /flash(SMARTFS) 마운트 + 애드온 목록 + 켜 둔 백그라운드 서비스
 *   5. 엔코더/버튼 폴링 루프 (2 ms 간격)
 *
 * 각 단계마다 시리얼(115200)에 한 줄씩 남긴다. 화면이 안 나올 때 어디까지
 * 갔는지 바로 알 수 있게 하기 위해서다.
 */
#include <nuttx/config.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "ats_lcd.h"
#include "ats_input.h"
#include "ats_si4732.h"
#include <arch/board/ats_mini_board.h>
#include "mr_addon.h"
#include "mr_draw.h"
#include "mr_fs.h"
#include "mr_gfx.h"
#include "mr_lua.h"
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

  printf("\n");
  printf("miniradio for NuttX — ATS-Mini (ESP32-S3 N16R8)\n");
  printf("boot: display init\n");

  ats_lcd_init();
  mr_ui_init();

  ats_mini_backlight(50);
  boot_screen("miniradio", "NuttX on ESP32-S3", 5);
  usleep(120000);

  if (!mr_store_load())
    {
      mr_settings_defaults();
      printf("boot: settings default\n");
    }
  else
    {
      printf("boot: settings loaded (band %d, %lu Hz)\n",
             (int)mr_cfg.band, (unsigned long)mr_cfg.freq);
    }

  ats_mini_backlight(mr_cfg.brightness);
  boot_screen("miniradio", "SI4732 tuning...", 45);

  printf("boot: SI4732 init\n");

  if (!mr_radio_open())
    {
      printf("boot: SI4732 not responding (check I2C/power)\n");
      boot_screen("SI4732", "not responding - check I2C", 100);
      usleep(900000);
    }
  else
    {
      ats_si_rev_t rev;

      if (ats_si_rev(&rev) == 0)
        {
          printf("boot: SI4732 chip rev %d fw %d.%d\n", rev.chip_rev,
                 rev.fw_major, rev.fw_minor);
        }

      printf("boot: tuned %s %lu Hz\n", mr_band_name(),
             (unsigned long)mr_cfg.freq);
      boot_screen("miniradio", mr_band_name(), 75);
      usleep(150000);
    }

  printf("boot: mounting /flash\n");

  if (mr_fs_mount())
    {
      int n = mr_addon_scan();

      printf("boot: /flash ready, %d addon(s)\n", n);

      boot_screen("miniradio", "add-ons ready", 90);
      mr_addon_boot_services();
      mr_put_start();
    }
  else
    {
      printf("boot: WARNING /flash unavailable (add-ons disabled)\n");
    }

  printf("boot: encoder init\n");
  ats_input_init();

  boot_screen("miniradio", "ready", 100);
  usleep(200000);
  printf("boot: ready\n");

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
