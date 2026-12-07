/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 *
 * 화면 상태 기계. 그리기는 mr_draw.c, 입력 하드웨어는 drv/ats_input.c.
 */
#include <nuttx/config.h>

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "mr_ui.h"
#include "mr_gfx.h"
#include "mr_theme.h"
#include "mr_store.h"
#include "mr_radio.h"
#include "ats_lcd.h"
#include "ats_si4732.h"
#include <arch/board/ats_mini_board.h>

mr_ui_t mr_ui;

/* 다시 그릴 필요가 있는가. 30 fps로 제한해 배터리를 아낀다. */
static bool     s_need_draw = true;
static uint32_t s_last_draw;

void mr_ui_invalidate(void)
{
  s_need_draw = true;
}

static uint16_t s_fb[MR_W * MR_H];   /* 108 KB BSS: 항상 그 자리에 둔다 */

/* ---- 메뉴 정의 ---- */

#define RK_ADJ   0
#define RK_ACT   1
#define RK_LIST  2

typedef struct
{
  const char *label;
  uint8_t     kind;
  uint8_t     id;
} mr_row_t;

static const char *const g_page_title[MR_MENU_PAGES] =
{
  "Radio", "Tune", "Audio", "Display", "System"
};

static const mr_row_t g_rows[MR_MENU_PAGES][MR_MENU_ROWS] =
{
  {
    { "Band",      RK_ADJ,  0 },
    { "Mode",      RK_ADJ,  1 },
    { "Step",      RK_ADJ,  2 },
    { "Bandwidth", RK_ADJ,  3 },
  },
  {
    { "Seek <",    RK_ACT,  0 },
    { "Seek >",    RK_ACT,  1 },
    { "Scan (ATS)", RK_ACT, 2 },
    { "BFO",       RK_ADJ,  3 },
    { "Presets",   RK_LIST, 4 },
  },
  {
    { "Volume",    RK_ADJ,  0 },
    { "Mute",      RK_ACT,  1 },
    { "AGC / ATT", RK_ADJ,  2 },
    { "AVC gain",  RK_ADJ,  3 },
    { "Soft mute", RK_ADJ,  4 },
    { "De-emph",   RK_ACT,  5 },
  },
  {
    { "Brightness", RK_ADJ, 0 },
    { "Theme",      RK_ACT, 1 },
    { "Clock",      RK_ACT, 2 },
    { "Screen off", RK_ACT, 3 },
  },
  {
    { "RDS",        RK_ACT, 0 },
    { "Stereo",     RK_ACT, 1 },
    { "Battery",    RK_ACT, 2 },
    { "Save preset", RK_ACT, 3 },
    { "About",      RK_ACT, 4 },
    { "Power off",  RK_ACT, 5 },
  },
};

static const uint8_t g_page_rows[MR_MENU_PAGES] = { 4, 5, 6, 4, 6 };

/* ---- 유틸 ---- */

uint32_t mr_millis(void)
{
  struct timespec ts;

  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint32_t)(ts.tv_sec * 1000u + (uint32_t)(ts.tv_nsec / 1000000));
}

void mr_ui_toast(const char *fmt, ...)
{
  va_list ap;

  va_start(ap, fmt);
  vsnprintf(mr_ui.toast, sizeof(mr_ui.toast), fmt, ap);
  va_end(ap);
  mr_ui.toast_until = mr_ui.now + 1600;
  s_need_draw = true;
}

static uint8_t moved_focus(uint8_t f, int dir)
{
  int v = (int)f + dir;

  if (v < FOCUS_NONE) v = FOCUS_VOL;
  if (v >= FOCUS_COUNT) v = FOCUS_NONE;
  return (uint8_t)v;
}

/* 현재 모드에 맞는 칩 순서 (FM은 BW·STEP, SSB는 BFO까지) */

void mr_ui_cycle_focus_value(int dir)
{
  switch (mr_ui.focus)
    {
      case FOCUS_BAND:
        mr_cycle_band(dir);
        break;

      case FOCUS_MODE:
        mr_cycle_mode(dir);
        break;

      case FOCUS_BW:
        mr_cycle_bw(dir);
        break;

      case FOCUS_STEP:
        mr_cycle_step(dir);
        break;

      case FOCUS_VOL:
        mr_cycle_volume(dir * 1);
        break;

      default:
        break;
    }

  mr_store_mark_dirty();
}

/* ---- 줄 값 문자열 ---- */

void mr_ui_row_value(uint8_t page, uint8_t row, char *buf, size_t len)
{
  const mr_row_t *r = &g_rows[page][row];

  switch (page)
    {
      case 0:
        switch (r->id)
          {
            case 0:
              snprintf(buf, len, "%s", mr_band_name());
              return;

            case 1:
              snprintf(buf, len, "%s", mr_mode_name((mr_mode_t)mr_cfg.mode));
              return;

            case 2:
              {
                uint32_t s = mr_step_hz();

                if (s >= 1000)
                  {
                    snprintf(buf, len, "%u k", (unsigned)(s / 1000));
                  }
                else
                  {
                    snprintf(buf, len, "%u Hz", (unsigned)s);
                  }

                return;
              }

            default:
              {
                static const char *const fm[] =
                { "AUTO", "110k", "84k", "60k", "40k" };
                static const char *const am[] =
                { "6.0k", "4.0k", "3.0k", "2.0k", "1.0k", "1.8k", "2.5k" };
                static const char *const ssb[] =
                { "1.2k", "2.2k", "3.0k", "4.0k", "500", "1.0k" };
                mr_class_t c = mr_class_of((mr_mode_t)mr_cfg.mode);

                if (c == MR_CLASS_FM)
                  {
                    snprintf(buf, len, "%s", fm[mr_cfg.bw_idx[0] % 5]);
                  }
                else if (c == MR_CLASS_AM)
                  {
                    snprintf(buf, len, "%s", am[mr_cfg.bw_idx[1] % 7]);
                  }
                else
                  {
                    snprintf(buf, len, "%s", ssb[mr_cfg.bw_idx[2] % 6]);
                  }

                return;
              }
          }

      case 1:
        switch (r->id)
          {
            case 0:
            case 1:
            case 2:
              buf[0] = 0;
              return;

            case 3:
              snprintf(buf, len, "%+d Hz", mr_cfg.bfo);
              return;

            default:
              {
                int empty = mr_preset_first_empty();
                int used = (empty < 0) ? MR_PRESET_SLOTS : empty;

                snprintf(buf, len, "%d / %d", used, MR_PRESET_SLOTS);
              }
              return;
          }

      case 2:
        switch (r->id)
          {
            case 0:
              if (mr_cfg.mute)
                {
                  snprintf(buf, len, "MUTE");
                }
              else
                {
                  snprintf(buf, len, "%u", mr_cfg.volume);
                }

              return;

            case 1:
              snprintf(buf, len, "%s", mr_cfg.mute ? "On" : "Off");
              return;

            case 2:
              if (mr_cfg.agc < 0)
                {
                  snprintf(buf, len, "AUTO");
                }
              else
                {
                  snprintf(buf, len, "ATT %d", mr_cfg.agc);
                }

              return;

            case 3:
              snprintf(buf, len, "%u dB", mr_cfg.avc);
              return;

            case 4:
              snprintf(buf, len, "%u dB", mr_cfg.softmute);
              return;

            default:
              snprintf(buf, len, "%s", mr_cfg.deemph75 ? "75us" : "50us");
              return;
          }

      case 3:
        switch (r->id)
          {
            case 0:
              snprintf(buf, len, "%u%%", mr_cfg.brightness);
              return;

            case 1:
              snprintf(buf, len, "%s", mr_cfg.theme ? "Dark" : "Light");
              return;

            case 2:
              snprintf(buf, len, "%s", mr_cfg.hour24 ? "24h" : "12h");
              return;

            default:
              snprintf(buf, len, ">");
              return;
          }

      default:
        switch (r->id)
          {
            case 0:
              snprintf(buf, len, "%s", mr_cfg.rds ? "On" : "Off");
              return;

            case 1:
              snprintf(buf, len, "%s",
                       mr_cfg.mode != MR_MODE_FM ? "-" :
                       (mr_cfg.mono ? "Mono" : "Auto"));
              return;

            case 2:
              snprintf(buf, len, "%u.%02uV %u%%",
                       mr_ui.batt_mv / 1000, (mr_ui.batt_mv / 10) % 100,
                       mr_ui.batt_pct);
              return;

            case 3:
              snprintf(buf, len, "+");
              return;

            case 4:
              snprintf(buf, len, ">");
              return;

            default:
              snprintf(buf, len, "hold");
              return;
          }
    }
}

uint8_t mr_ui_page_rows(uint8_t page)
{
  return g_page_rows[page % MR_MENU_PAGES];
}

const char *mr_ui_page_title(uint8_t page)
{
  return g_page_title[page % MR_MENU_PAGES];
}

const char *mr_ui_row_label(uint8_t page, uint8_t row)
{
  return g_rows[page % MR_MENU_PAGES][row % MR_MENU_ROWS].label;
}

const char *mr_ui_row_value_str(uint8_t page, uint8_t row)
{
  static char buf[32];

  mr_ui_row_value(page, row, buf, sizeof(buf));
  return buf;
}

/* ---- 동작 ---- */

static void ui_enter_menu(void)
{
  mr_ui.view = VIEW_MENU;
  mr_ui.row = 0;
  mr_ui.slide = 0;
  mr_ui.adjust = false;
}

static void ui_enter_list(uint8_t kind)
{
  mr_ui.view = VIEW_LIST;
  mr_ui.list = kind;
  mr_ui.list_sel = 0;
  mr_ui.list_top = 0;
  mr_ui.adjust = false;
}

static void ui_back(void)
{
  switch (mr_ui.view)
    {
      case VIEW_LIST:
        mr_ui.view = VIEW_MENU;
        break;

      case VIEW_ABOUT:
      case VIEW_SCAN:
      case VIEW_SLEEP:
        mr_ui.view = mr_ui.prev_view;
        break;

      case VIEW_MENU:
        mr_ui.view = VIEW_MAIN;
        mr_ui.focus = FOCUS_NONE;
        break;

      default:
        break;
    }
}

static void ui_action(uint8_t page, uint8_t id)
{
  switch (page)
    {
      case 1:
        if (id == 0)
          {
            mr_radio_seek(-1);
            mr_ui_toast("SEEK <");
          }
        else if (id == 1)
          {
            mr_radio_seek(+1);
            mr_ui_toast("SEEK >");
          }
        else if (id == 2)
          {
            mr_ui.prev_view = VIEW_MENU;
            mr_ui.view = VIEW_SCAN;
            mr_scan_begin();
          }
        else
          {
            ui_enter_list(LIST_PRESET);
          }

        break;

      case 2:
        if (id == 1)
          {
            mr_toggle_mute();
            mr_ui_toast(mr_cfg.mute ? "MUTE ON" : "MUTE OFF");
          }
        else if (id == 5)
          {
            mr_toggle_deemph();
            mr_ui_toast(mr_cfg.deemph75 ? "DE-EMPH 75us" : "DE-EMPH 50us");
          }

        break;

      case 3:
        if (id == 1)
          {
            mr_toggle_theme();
          }
        else if (id == 2)
          {
            mr_toggle_hour24();
          }
        else if (id == 3)
          {
            mr_ui.prev_view = VIEW_MENU;
            mr_ui.view = VIEW_SLEEP;
          }

        break;

      default:
        if (page == 4)
          {
            if (id == 0)
              {
                mr_toggle_rds();
                mr_ui_toast(mr_cfg.rds ? "RDS ON" : "RDS OFF");
              }
            else if (id == 1)
              {
                mr_toggle_mono();
                mr_ui_toast(mr_cfg.mono ? "MONO" : "STEREO AUTO");
              }
            else if (id == 3)
              {
                int slot = mr_preset_first_empty();

                if (slot < 0)
                  {
                    slot = 0;
                  }

                mr_preset_save_current(slot);
                mr_ui_toast("PRESET %d SAVED", slot + 1);
              }
            else if (id == 4)
              {
                mr_ui.prev_view = VIEW_MENU;
                mr_ui.view = VIEW_ABOUT;
              }
            else if (id == 5)
              {
                mr_ui_toast("POWER OFF");
              }
          }

        break;
    }

  mr_store_mark_dirty();
}

static void ui_click_menu(void)
{
  const mr_row_t *r = &g_rows[mr_ui.page][mr_ui.row];

  if (mr_ui.adjust)
    {
      mr_ui.adjust = false;
      mr_store_mark_dirty();
      return;
    }

  switch (r->kind)
    {
      case RK_ADJ:
        mr_ui.adjust = true;
        break;

      case RK_ACT:
        ui_action(mr_ui.page, r->id);
        break;

      default:
        ui_action(mr_ui.page, r->id);
        break;
    }
}

static void ui_click_list(void)
{
  if (mr_ui.list == LIST_BAND)
    {
      mr_band_select(mr_ui.list_sel);
      mr_ui.view = VIEW_MAIN;
      mr_ui.focus = FOCUS_NONE;
      mr_ui_toast("BAND %s", mr_band_name());
    }
  else
    {
      if (mr_cfg.preset[mr_ui.list_sel].hz != 0)
        {
          mr_preset_recall(mr_ui.list_sel);
          mr_ui.view = VIEW_MAIN;
          mr_ui.focus = FOCUS_NONE;
          mr_ui_toast("PRESET %d", mr_ui.list_sel + 1);
        }
    }

  mr_store_mark_dirty();
}

/* ---- 초기화 ---- */

void mr_ui_init(void)
{
  memset(&mr_ui, 0, sizeof(mr_ui));
  mr_ui.view = VIEW_MAIN;
  mr_ui.focus = FOCUS_NONE;
  mr_ui.batt_pct = 100;

  mr_gfx_init(s_fb);
}

/* ---- 입력 ---- */

void mr_ui_encoder(int32_t delta)
{
  if (delta == 0)
    {
      return;
    }

  s_need_draw = true;

  switch (mr_ui.view)
    {
      case VIEW_MAIN:
        if (mr_ui.focus == FOCUS_NONE)
          {
            mr_tune_step(delta);
            mr_store_mark_dirty();
          }
        else
          {
            mr_ui_cycle_focus_value(delta > 0 ? 1 : -1);
          }

        break;

      case VIEW_MENU:
        if (mr_ui.adjust)
          {
            int dir = delta > 0 ? 1 : -1;

            switch (mr_ui.page)
              {
                case 0:
                  if (mr_ui.row == 0) mr_cycle_band(dir);
                  else if (mr_ui.row == 1) mr_cycle_mode(dir);
                  else if (mr_ui.row == 2) mr_cycle_step(dir);
                  else mr_cycle_bw(dir);
                  break;

                case 1:
                  if (mr_ui.row == 3)
                    {
                      mr_cfg.bfo = (int16_t)(mr_cfg.bfo + dir * 50);
                      if (mr_cfg.bfo > 5000) mr_cfg.bfo = 5000;
                      if (mr_cfg.bfo < -5000) mr_cfg.bfo = -5000;

                      if (mr_class_of((mr_mode_t)mr_cfg.mode) == MR_CLASS_SSB)
                        {
                          ats_si_bfo(mr_cfg.bfo);
                        }
                    }
                  break;

                case 2:
                  if (mr_ui.row == 0) mr_cycle_volume(dir);
                  else if (mr_ui.row == 2) mr_cycle_agc(dir);
                  else if (mr_ui.row == 3) mr_cycle_avc(dir);
                  else if (mr_ui.row == 4) mr_cycle_softmute(dir);
                  break;

                case 3:
                  if (mr_ui.row == 0) mr_cycle_brightness(dir);
                  break;

                default:
                  break;
              }

            mr_store_mark_dirty();
          }
        else
          {
            int16_t r = (int16_t)mr_ui.row + (delta > 0 ? 1 : -1);

            if (r < 0)
              {
                /* 첫 줄에서 한 칸 더 올리면 이전 페이지로 */
                mr_ui.page = (uint8_t)((mr_ui.page + MR_MENU_PAGES - 1) %
                                       MR_MENU_PAGES);
                mr_ui.row = (int8_t)(g_page_rows[mr_ui.page] - 1);
                mr_ui.slide = -320;
                mr_ui.slide_t = mr_ui.now;
              }
            else if (r >= g_page_rows[mr_ui.page])
              {
                mr_ui.page = (uint8_t)((mr_ui.page + 1) % MR_MENU_PAGES);
                mr_ui.row = 0;
                mr_ui.slide = 320;
                mr_ui.slide_t = mr_ui.now;
              }
            else
              {
                mr_ui.row = (int8_t)r;
              }
          }

        break;

      case VIEW_LIST:
        {
          int n = (mr_ui.list == LIST_BAND) ? MR_BAND_COUNT : MR_PRESET_SLOTS;

          mr_ui.list_sel += (delta > 0 ? 1 : -1);
          if (mr_ui.list_sel < 0) mr_ui.list_sel = (int16_t)(n - 1);
          if (mr_ui.list_sel >= n) mr_ui.list_sel = 0;

          if (mr_ui.list_sel < mr_ui.list_top)
            {
              mr_ui.list_top = mr_ui.list_sel;
            }
          else if (mr_ui.list_sel >= mr_ui.list_top + MR_LIST_ROWS)
            {
              mr_ui.list_top = (int16_t)(mr_ui.list_sel - MR_LIST_ROWS + 1);
            }
        }
        break;

      case VIEW_ABOUT:
      case VIEW_SCAN:
        break;

      case VIEW_SLEEP:
        mr_ui.view = mr_ui.prev_view;
        ats_mini_backlight(mr_cfg.brightness);
        break;

      default:
        break;
    }
}

void mr_ui_click(void)
{
  s_need_draw = true;
  switch (mr_ui.view)
    {
      case VIEW_MAIN:
        if (mr_ui.focus == FOCUS_NONE)
          {
            mr_ui.focus = FOCUS_BAND;
          }
        else
          {
            mr_ui.focus = moved_focus(mr_ui.focus, 1);
          }

        break;

      case VIEW_MENU:
        ui_click_menu();
        break;

      case VIEW_LIST:
        ui_click_list();
        break;

      case VIEW_SCAN:
        mr_ui.view = VIEW_MAIN;
        mr_ui_toast("SCAN: %d", mr_scan_found());
        break;

      case VIEW_ABOUT:
      case VIEW_SLEEP:
        mr_ui.view = mr_ui.prev_view;
        break;

      default:
        break;
    }
}

void mr_ui_longpress(void)
{
  s_need_draw = true;
  switch (mr_ui.view)
    {
      case VIEW_MAIN:
        ui_enter_menu();
        break;

      case VIEW_MENU:
        if (mr_ui.adjust)
          {
            mr_ui.adjust = false;
          }
        else
          {
            mr_ui.view = VIEW_MAIN;
            mr_ui.focus = FOCUS_NONE;
          }

        break;

      case VIEW_LIST:
        mr_ui.view = VIEW_MENU;
        break;

      case VIEW_SCAN:
        mr_ui.view = VIEW_MAIN;
        mr_ui_toast("SCAN STOP");
        break;

      default:
        ui_back();
        break;
    }
}

/* ---- 주기 작업 ---- */

bool mr_ui_scanning(void)
{
  return mr_ui.view == VIEW_SCAN;
}

void mr_ui_clock_text(char *buf, size_t len)
{
  time_t now = time(NULL);
  struct tm tmv;

  localtime_r(&now, &tmv);

  if (mr_cfg.hour24)
    {
      snprintf(buf, len, "%02d:%02d", tmv.tm_hour, tmv.tm_min);
    }
  else
    {
      int h = tmv.tm_hour % 12;

      if (h == 0)
        {
          h = 12;
        }

      snprintf(buf, len, "%d:%02d", h, tmv.tm_min);
    }
}

static void ui_poll_environment(uint32_t now)
{
  if (now - mr_ui.rsq_at < 250)
    {
      return;
    }

  mr_ui.rsq_at = now;

  {
    mr_rsq_t prev = mr_ui.rsq;

    mr_radio_rsq(&mr_ui.rsq);

    if (memcmp(&prev, &mr_ui.rsq, sizeof(prev)) != 0)
      {
        s_need_draw = true;
      }
  }

  if (mr_cfg.mode == MR_MODE_FM && mr_cfg.rds)
    {
      char ps[9];
      char rt[65];

      if (mr_radio_rds(ps, rt))
        {
          memcpy(mr_ui.ps, ps, sizeof(mr_ui.ps));
          memcpy(mr_ui.rds_rt, rt, sizeof(mr_ui.rds_rt));
        }
    }

  int mv = ats_mini_battery_mv();

  if (mv > 0 && mv != mr_ui.batt_mv)
    {
      s_need_draw = true;
      mr_ui.batt_mv = (uint16_t)mv;

      int pct;

      if (mv >= 4000) pct = 100;
      else if (mv <= 3500) pct = 0;
      else if (mv >= 3900) pct = 90 + (mv - 3900) * 10 / 100;
      else pct = (mv - 3500) * 90 / 400;

      mr_ui.batt_pct = (uint8_t)pct;
    }
}

void mr_ui_tick(uint32_t now_ms)
{
  mr_ui.now = now_ms;
  mr_ui.clock_sec = now_ms / 1000;

  mr_radio_service(now_ms);
  ui_poll_environment(now_ms);
  mr_store_flush_due(now_ms);

  if (mr_ui.view == VIEW_SCAN)
    {
      static uint32_t last;

      if (now_ms - last >= 45)
        {
          last = now_ms;
          s_need_draw = true;

          if (!mr_scan_step())
            {
              mr_ui_toast("SCAN DONE: %d", mr_scan_found());
              mr_ui.view = VIEW_MAIN;
            }
        }
    }

  /* 시계는 분 단위로만 바뀐다 */

  {
    static uint32_t last_min = 0xFFFFFFFF;

    if (mr_ui.clock_sec / 60 != last_min)
      {
        last_min = mr_ui.clock_sec / 60;
        s_need_draw = true;
      }
  }

  if ((int32_t)(mr_ui.now - mr_ui.toast_until) < 0)
    {
      s_need_draw = true;
    }

  /* 페이지 전환 슬라이드: 160ms 동안 320px */

  if (mr_ui.slide != 0)
    {
      s_need_draw = true;

      uint32_t dt = now_ms - mr_ui.slide_t;
      int32_t step = (int32_t)(320 * 2 * (int32_t)dt / 160);

      if (step > 320) step = 320;
      mr_ui.slide_t = now_ms;

      if (mr_ui.slide > 0)
        {
          mr_ui.slide -= (int16_t)step;

          if (mr_ui.slide < 0)
            {
              mr_ui.slide = 0;
            }
        }
      else
        {
          mr_ui.slide += (int16_t)step;

          if (mr_ui.slide > 0)
            {
              mr_ui.slide = 0;
            }
        }
    }

  /* 30 fps 상한: 바뀐 것이 있을 때만, 그리고 너무 자주는 그리지 않는다 */

  if (s_need_draw && (uint32_t)(now_ms - s_last_draw) >= 30)
    {
      s_last_draw = now_ms;
      s_need_draw = false;
      mr_ui_render();
    }
}

void mr_ui_flush_all(void)
{
  extern void ats_lcd_flush(int x, int y, int w, int h,
                            const uint16_t *px, int stride);

  ats_lcd_flush(0, 0, MR_W, MR_H, s_fb, MR_W);
}

void mr_ui_render(void)
{
  int x, y, w, h;

  mr_draw_all();

  if (mr_gfx_take_dirty(&x, &y, &w, &h))
    {
      ats_lcd_flush(x, y, w, h, s_fb, MR_W);
    }
}
