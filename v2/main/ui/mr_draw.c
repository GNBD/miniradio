/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 *
 * 화면 그리기. iOS · One UI 스타일에 맞춰 그룹 배경 위에 둥근 카드를 얹고,
 * 시그니처 블루 하나만 포인트로 쓴다. 정보는 프로 DX 수신기처럼 촘촘히.
 */

#include <stdio.h>
#include <string.h>

#include "mr_ui.h"
#include "mr_draw.h"
#include "mr_addon.h"
#include "mr_fs.h"
#include "mr_gfx.h"
#include "mr_theme.h"
#include "mr_radio.h"
#include "mr_wifi.h"
#include "ats_lcd.h"

static const mr_theme_t *T;

/* ---- 작은 도우미 ---- */

/* 소수점을 쓰지 않는다: NuttX 기본 printf에 부동소수 지원이 없어도 되게 */

static void fmt_hz(char *buf, size_t len, uint32_t hz, uint32_t div,
                   unsigned decimals)
{
  uint32_t whole = hz / div;
  uint32_t frac;

  if (decimals == 0)
    {
      snprintf(buf, len, "%lu", (unsigned long)whole);
      return;
    }

  frac = (hz % div) / (div / 100);

  snprintf(buf, len, "%lu.%02lu", (unsigned long)whole,
           (unsigned long)frac);
}

static int vcenter(int y, int h, const mr_font_t *f)
{
  return y + (h - mr_text_h(f)) / 2 + 1;
}

static int clamp(int v, int lo, int hi)
{
  return v < lo ? lo : (v > hi ? hi : v);
}

static void text_ellipsis(int x, int y, int maxw, const mr_font_t *f,
                          const char *s, uint16_t c)
{
  char buf[64];
  size_t n;

  if (mr_text_w(f, s) <= maxw)
    {
      mr_text(x, y, f, s, c);
      return;
    }

  n = strlen(s);
  if (n >= sizeof(buf))
    {
      n = sizeof(buf) - 1;
    }

  while (n > 0)
    {
      memcpy(buf, s, n);
      buf[n] = 0;
      snprintf(buf + n, sizeof(buf) - n, "\xE2\x80\xA6");

      if (mr_text_w(f, buf) <= maxw)
        {
          mr_text(x, y, f, buf, c);
          return;
        }

      n--;
    }
}

/* 캡슐 칩: 위에 작은 라벨, 아래에 값 */
static void chip(int x, int y, int w, int h, const char *label,
                 const char *value, bool active, bool adjusting)
{
  uint16_t fill = active ? T->accent : T->card;
  uint16_t fg = active ? T->on_accent : T->text;
  uint16_t lab = active ? T->on_accent : T->text2;

  mr_fill_round(x, y, w, h, 7, fill);

  if (adjusting && active)
    {
      mr_stroke_round(x, y, w, h, 7, T->on_accent);
    }

  mr_text_c(x + w / 2, y + 3, &mr_font_label, label, lab);
  mr_text_c(x + w / 2, y + 11, &mr_font_bodyb, value, fg);
}

static void card(int x, int y, int w, int h, int r)
{
  mr_fill_round(x + 1, y + 2, w - 2, h, r, T->dark ? 0x0000 : 0xE7BE);
  mr_fill_round(x, y, w, h, r, T->card);
}

/* ---- 상단 상태바 ---- */

static void draw_status(void)
{
  char clock[12];
  char pct[8];

  mr_fill(0, 0, MR_W, 18, T->bg);

  mr_ui_clock_text(clock, sizeof(clock));
  mr_text(8, 5, &mr_font_small, clock, T->text);

  snprintf(pct, sizeof(pct), "%u", mr_ui.batt_pct);
  mr_text_r(280, 5, &mr_font_tiny, pct, T->text2);
  mr_icon_battery(286, 5, 22, 9, mr_ui.batt_pct,
                  mr_ui.batt_pct <= 15 ? T->red : T->text);

  if (mr_wifi_connected())
    {
      int level = 1;

      if (mr_wifi_rssi() > -55) level = 4;
      else if (mr_wifi_rssi() > -67) level = 3;
      else if (mr_wifi_rssi() > -78) level = 2;

      mr_icon_signal(202, 6, 9, level, T->accent);
    }
  else if (mr_wifi_enabled())
    {
      mr_text(202, 5, &mr_font_label, "WIFI", T->text3);
    }

  if (mr_cfg.mute)
    {
      mr_icon_speaker(252, 5, 1, T->text2);
    }

  if (mr_cfg.mode == MR_MODE_FM && mr_ui.stereo)
    {
      mr_text(232, 5, &mr_font_label, "ST", T->accent);
    }
  else if (mr_cfg.mode == MR_MODE_FM && mr_cfg.mono)
    {
      mr_text(232, 5, &mr_font_label, "MONO", T->text3);
    }
}

/* ---- 메인 화면 ---- */

static void fmt_freq(char *buf, size_t len)
{
  uint32_t f = mr_cfg.freq;

  if (mr_cfg.mode == MR_MODE_FM)
    {
      fmt_hz(buf, len, f, 1000000, 2);
    }
  else if (mr_cfg.mode == MR_MODE_AM)
    {
      snprintf(buf, len, "%lu", (unsigned long)(f / 1000));
    }
  else
    {
      fmt_hz(buf, len, f, 1000, 2);
    }
}

static const char *freq_unit(void)
{
  switch (mr_cfg.mode)
    {
      case MR_MODE_FM:  return "MHz";
      case MR_MODE_AM:  return "kHz";
      default:          return "kHz";
    }
}

static void draw_chips(void)
{
  static const int widths[5] = { 56, 48, 52, 50, 46 };
  static const char *labels[5] =
  {
    "BAND", "MODE", "BW", "STEP", "VOL"
  };
  char values[5][12];
  int x = 8;
  int i;

  snprintf(values[0], sizeof(values[0]), "%s", mr_band_name());
  snprintf(values[1], sizeof(values[1]), "%s", mr_mode_name(
           (mr_mode_t)mr_cfg.mode));

  {
    uint32_t s = mr_step_hz();

    if (s >= 1000)
      {
        snprintf(values[3], sizeof(values[3]), "%uk", (unsigned)(s / 1000));
      }
    else
      {
        snprintf(values[3], sizeof(values[3]), "%uHz", (unsigned)s);
      }
  }

  {
    mr_class_t c = mr_class_of((mr_mode_t)mr_cfg.mode);

    if (c == MR_CLASS_FM)
      {
        static const char *const n[] = { "AUTO", "110k", "84k", "60k", "40k" };
        snprintf(values[2], sizeof(values[2]), "%s", n[mr_cfg.bw_idx[0] % 5]);
      }
    else if (c == MR_CLASS_AM)
      {
        static const char *const n[] =
        { "6.0k", "4.0k", "3.0k", "2.0k", "1.0k", "1.8k", "2.5k" };
        snprintf(values[2], sizeof(values[2]), "%s", n[mr_cfg.bw_idx[1] % 7]);
      }
    else
      {
        static const char *const n[] = { "1.2k", "2.2k", "3.0k", "4.0k",
                                         "500", "1.0k" };
        snprintf(values[2], sizeof(values[2]), "%s", n[mr_cfg.bw_idx[2] % 6]);
      }
  }

  snprintf(values[4], sizeof(values[4]), "%u", mr_cfg.volume);

  for (i = 0; i < 5; i++)
    {
      chip(x, 18, widths[i], 24, labels[i], values[i],
           mr_ui.focus == (uint8_t)(i + 1), mr_ui.focus == (uint8_t)(i + 1));
      x += widths[i] + 3;
    }

  /* 오른쪽: RDS / 스캔 상태 배지 */
  if (x + 34 <= 312)
    {
      if (mr_cfg.mode == MR_MODE_FM && mr_cfg.rds)
        {
          mr_fill_round(x, 23, 34, 15, 7, T->accent_dim);
          mr_text_c(x + 17, vcenter(23, 15, &mr_font_label), &mr_font_label,
                    "RDS", T->accent);
        }
      else if (mr_cfg.mute)
        {
          mr_fill_round(x, 23, 34, 15, 7, T->chip);
          mr_text_c(x + 17, vcenter(23, 15, &mr_font_label), &mr_font_label,
                    "MUTE", T->text2);
        }
    }
}

static void draw_freq_card(void)
{
  char freq[16];
  int y = 46;
  int x = 6;
  int w = 308;
  int h = 56;

  card(x, y, w, h, 12);

  fmt_freq(freq, sizeof(freq));
  mr_text_r(206, y + 8, &mr_font_digit, freq, T->text);
  mr_text(210, y + 30, &mr_font_small, freq_unit(), T->text2);

  /* 모드 배지 */
  {
    const char *badge = mr_mode_badge((mr_mode_t)mr_cfg.mode);
    int bw = mr_text_w(&mr_font_bodyb, badge) + 16;

    mr_fill_round(x + w - bw - 8, y + 8, bw, 18, 9,
                  mr_cfg.mode == MR_MODE_FM ? T->accent : T->accent);
    mr_text_c(x + w - bw - 8 + bw / 2, y + 11, &mr_font_bodyb, badge,
              T->on_accent);
  }

  /* 주파수 아래: RDS 또는 밴드·모드 정보 */
  if (mr_cfg.mode == MR_MODE_FM && mr_cfg.rds && mr_ui.ps[0])
    {
      char line[80];

      snprintf(line, sizeof(line), "%s  %s", mr_ui.ps, mr_ui.rds_rt);
      text_ellipsis(x + 12, y + 39, w - 80, &mr_font_tiny, line, T->text2);
    }
  else
    {
      char line[48];

      if (mr_cfg.mode == MR_MODE_FM && mr_cfg.rds)
        {
          snprintf(line, sizeof(line), "RDS searching...");
        }
      else if (mr_class_of((mr_mode_t)mr_cfg.mode) == MR_CLASS_SSB)
        {
          snprintf(line, sizeof(line), "BFO %+d Hz", mr_cfg.bfo);
        }
      else
        {
          snprintf(line, sizeof(line), "%s band  %s", mr_band_name(),
                   mr_mode_name((mr_mode_t)mr_cfg.mode));
        }

      mr_text(x + 12, y + 39, &mr_font_tiny, line, T->text2);
    }
}

static void draw_bars(void)
{
  int y = 106;
  int bx = 64;
  int bw = 190;
  char buf[20];
  int pct;

  /* RSSI */

  mr_text(8, y + 2, &mr_font_label, "RSSI", T->text2);

  {
    int s = (mr_ui.rsq.rssi - 10) * 100 / 50;   /* 10..60 dBuV */

    pct = clamp(s, 0, 100);
  }

  mr_fill_round(bx, y + 3, bw, 7, 3, T->track);
  mr_fill_round(bx, y + 3, bw * pct / 100, 7, 3,
                mr_ui.rsq.rssi < 12 ? T->orange : T->accent);

  /* S-미터 눈금 */
  {
    int i;

    for (i = 1; i < 10; i++)
      {
        int tx = bx + bw * i / 10;

        mr_fill(tx, y + 2, 1, 2, T->card);
      }
  }


  snprintf(buf, sizeof(buf), "%d", mr_ui.rsq.rssi);
  mr_text_r(306, y, &mr_font_bodyb, buf, T->text);
  mr_text_r(306 - mr_text_w(&mr_font_bodyb, buf) - 4, y + 4, &mr_font_tiny,
            "dBuV", T->text3);

  /* SNR */

  y = 120;
  mr_text(8, y + 2, &mr_font_label, "SNR", T->text2);

  pct = clamp(mr_ui.rsq.snr * 100 / 30, 0, 100);
  mr_fill_round(bx, y + 3, bw, 7, 3, T->track);
  mr_fill_round(bx, y + 3, bw * pct / 100, 7, 3,
                mr_ui.rsq.snr < 5 ? T->orange : T->green);

  snprintf(buf, sizeof(buf), "%d", mr_ui.rsq.snr);
  mr_text_r(306, y, &mr_font_bodyb, buf, T->text);
  mr_text_r(306 - mr_text_w(&mr_font_bodyb, buf) - 4, y + 4, &mr_font_tiny,
            "dB", T->text3);
}

static void draw_dial(void)
{
  int y = 132;
  int x0 = 12;
  int x1 = 308;
  int w = x1 - x0;
  uint32_t lo = mr_band_min();
  uint32_t hi = mr_band_max();
  char buf[16];
  int i;

  /* 트랙 */
  mr_fill_round(x0, y + 6, w, 4, 2, T->track);

  /* 눈금 */
  for (i = 0; i <= 40; i++)
    {
      int tx = x0 + w * i / 40;
      int major = (i % 5) == 0;
      uint16_t c = mr_ui.focus ? T->text : T->text3;

      mr_fill(tx, y + (major ? 2 : 7), 1, major ? 4 : 2, c);
    }

  /* 현재 주파수 마커 */
  if (hi > lo)
    {
      int px = x0 + (int)((uint64_t)(mr_cfg.freq - lo) * (uint64_t)w /
                          (uint64_t)(hi - lo));

      px = clamp(px, x0, x1 - 1);
      mr_fill_round(px - 2, y + 3, 5, 10, 2, T->accent);
      mr_fill(px, y + 13, 1, 2, T->accent);
    }

  /* 양 끝 주파수 라벨 */
  if (mr_cfg.mode == MR_MODE_FM)
    {
      snprintf(buf, sizeof(buf), "%lu", (unsigned long)(lo / 1000000));
      mr_text(x0, y + 10, &mr_font_tiny, buf, T->text3);
      snprintf(buf, sizeof(buf), "%lu", (unsigned long)(hi / 1000000));
      mr_text_r(x1, y + 10, &mr_font_tiny, buf, T->text3);
    }
  else
    {
      snprintf(buf, sizeof(buf), "%u", (unsigned)(lo / 1000));
      mr_text(x0, y + 10, &mr_font_tiny, buf, T->text3);
      snprintf(buf, sizeof(buf), "%u", (unsigned)(hi / 1000));
      mr_text_r(x1, y + 10, &mr_font_tiny, buf, T->text3);
    }
}

static void draw_info(void)
{
  int y = 152;
  int x = 8;
  char buf[20];

  /* AGC · ATT 합친 칩 */
  if (mr_cfg.agc < 0)
    {
      snprintf(buf, sizeof(buf), "AGC AUTO");
    }
  else
    {
      snprintf(buf, sizeof(buf), "ATT %d", mr_cfg.agc);
    }

  mr_fill_round(x, y, 62, 14, 7, T->card);
  mr_text_c(x + 31, y + 3, &mr_font_tiny, buf, T->text2);
  x += 66;

  /* AFC */
  mr_fill_round(x, y, 50, 14, 7, T->card);
  mr_text_c(x + 25, y + 3, &mr_font_tiny,
            mr_ui.rsq.afc_ok ? "AFC OK" : "AFC --",
            mr_ui.rsq.afc_ok ? T->green : T->orange);
  x += 54;

  /* AVC */
  snprintf(buf, sizeof(buf), "AVC %u", mr_cfg.avc);
  mr_fill_round(x, y, 54, 14, 7, T->card);
  mr_text_c(x + 27, y + 3, &mr_font_tiny, buf, T->text2);
  x += 58;

  /* SQ */
  mr_fill_round(x, y, 46, 14, 7, T->card);
  mr_text_c(x + 23, y + 3, &mr_font_tiny,
            mr_cfg.squelch ? "SQ ON" : "SQ OFF",
            mr_cfg.squelch ? T->accent : T->text2);
  x += 50;

  /* 디엠퍼시스 */
  snprintf(buf, sizeof(buf), "%s", mr_cfg.deemph75 ? "75us" : "50us");
  mr_fill_round(x, y, 44, 14, 7, T->card);
  mr_text_c(x + 22, y + 3, &mr_font_tiny, buf, T->text2);
}

static void draw_toast(void)
{
  if (mr_ui.toast[0] == 0 || (int32_t)(mr_ui.now - mr_ui.toast_until) > 0)
    {
      return;
    }

  int w = mr_text_w(&mr_font_bodyb, mr_ui.toast) + 24;
  int x = (MR_W - w) / 2;
  int y = 118;

  mr_fill_round(x, y, w, 24, 12, T->dark ? 0xFFFF : 0x0000);
  mr_text_c(MR_W / 2, y + 5, &mr_font_bodyb, mr_ui.toast,
            T->dark ? 0x0000 : 0xFFFF);
}

static void draw_main(void)
{
  draw_status();
  draw_chips();
  draw_freq_card();
  draw_bars();
  draw_dial();
  draw_info();
}

/* ---- 메뉴 ---- */

static void draw_menu_page(uint8_t page, int xoff, int8_t sel, bool adjust)
{
  int y0 = 36;
  int rowh = 26;
  int gap = 3;
  int x = 8 + xoff;
  int w = 304;
  int rows = mr_ui_page_rows(page);
  int visible = 4;
  int top;
  int i;

  if (rows > visible)
    {
      top = sel - (visible - 1);
      if (top < 0)
        {
          top = 0;
        }

      if (top > rows - visible)
        {
          top = rows - visible;
        }
    }
  else
    {
      top = 0;
    }

  for (i = top; i < rows && i < top + visible; i++)
    {
      int ry = y0 + (i - top) * (rowh + gap);
      const char *label = mr_ui_row_label(page, (uint8_t)i);
      const char *value = mr_ui_row_value_str(page, (uint8_t)i);
      bool is_sel = (i == sel);

      if (is_sel && adjust)
        {
          mr_fill_round(x, ry, w, rowh, 10, T->accent);
          mr_text(x + 16, vcenter(ry, rowh, &mr_font_bodyb), &mr_font_bodyb,
                  label, T->on_accent);
          mr_text_r(x + w - 16, vcenter(ry, rowh, &mr_font_bodyb),
                    &mr_font_bodyb, value, T->on_accent);
        }
      else
        {
          mr_fill_round(x, ry, w, rowh, 10, T->card);

          if (is_sel)
            {
              mr_stroke_round(x, ry, w, rowh, 10, T->accent);
            }

          mr_text(x + 16, vcenter(ry, rowh, &mr_font_body), &mr_font_body,
                  label, is_sel ? T->accent : T->text);
          mr_text_r(x + w - 16, vcenter(ry, rowh, &mr_font_body),
                    &mr_font_body, value, T->text2);
        }
    }

  /* 스크롤 표시 */
  if (rows > visible)
    {
      int track_y = y0;
      int track_h = visible * (rowh + gap) - gap;
      int bar_h = track_h * visible / rows;
      int bar_y = track_y + (track_h - bar_h) * top / (rows - visible);

      mr_fill_round(314 + xoff, track_y, 3, track_h, 1, T->track);
      mr_fill_round(314 + xoff, bar_y, 3, bar_h, 1, T->text3);
    }
}

static void draw_menu_header(uint8_t page, int xoff)
{
  char idx[10];

  mr_text(12 + xoff, 9, &mr_font_title, mr_ui_page_title(page), T->text);
  snprintf(idx, sizeof(idx), "%u / %d", page + 1, MR_MENU_PAGES);
  mr_text_r(308 + xoff, 14, &mr_font_tiny, idx, T->text2);
}

static void draw_menu_dots(uint8_t page)
{
  int i;
  int cx = MR_W / 2 - (MR_MENU_PAGES - 1) * 7;

  for (i = 0; i < MR_MENU_PAGES; i++)
    {
      if (i == page)
        {
          mr_fill_round(cx - 1, 162, 10, 5, 2, T->accent);
        }
      else
        {
          mr_fill_round(cx + 1, 163, 5, 3, 1, T->text3);
        }

      cx += 14;
    }
}

static void draw_menu(void)
{
  mr_fill(0, 0, MR_W, MR_H, T->bg);

  if (mr_ui.slide != 0)
    {
      int off = mr_ui.slide;
      uint8_t other = mr_ui.slide > 0 ?
        (uint8_t)((mr_ui.page + MR_MENU_PAGES - 1) % MR_MENU_PAGES) :
        (uint8_t)((mr_ui.page + 1) % MR_MENU_PAGES);

      mr_gfx_clip(0, 32, MR_W, MR_H - 32);

      if (mr_ui.slide > 0)
        {
          draw_menu_page(other, off - 320, mr_ui.row, false);
          draw_menu_page(mr_ui.page, off, mr_ui.row, mr_ui.adjust);
        }
      else
        {
          draw_menu_page(mr_ui.page, off, mr_ui.row, mr_ui.adjust);
          draw_menu_page(other, off + 320, mr_ui.row, false);
        }

      mr_gfx_clip_off();
    }
  else
    {
      draw_menu_page(mr_ui.page, 0, mr_ui.row, mr_ui.adjust);
    }

  draw_menu_header(mr_ui.page, 0);
  draw_menu_dots(mr_ui.page);

  mr_text(12, 157, &mr_font_tiny, "hold: back", T->text3);
}

/* ---- 목록 ---- */

static void draw_list(void)
{
  int y0 = 40;
  int rowh = 26;
  int gap = 3;
  int i;

  mr_fill(0, 0, MR_W, MR_H, T->bg);

  const char *title = (mr_ui.list == LIST_BAND) ? "Bands" : "Presets";
  char idx[24];
  int n = (mr_ui.list == LIST_BAND) ? MR_BAND_COUNT : MR_PRESET_SLOTS;

  mr_text(12, 10, &mr_font_title, title, T->text);
  snprintf(idx, sizeof(idx), "%d / %d", mr_ui.list_sel + 1, n);
  mr_text_r(308, 15, &mr_font_tiny, idx, T->text2);

  for (i = 0; i < MR_LIST_ROWS; i++)
    {
      int idx2 = mr_ui.list_top + i;
      int ry = y0 + i * (rowh + gap);
      char left[24];
      char right[24];
      bool sel;
      bool empty = false;

      if (idx2 >= n)
        {
          break;
        }

      sel = (idx2 == mr_ui.list_sel);

      if (mr_ui.list == LIST_BAND)
        {
          const mr_band_t *b = &mr_band_table[idx2];

          snprintf(left, sizeof(left), "%s", b->name);

          if (b->min_hz >= 1000000)
            {
              char a[12];
              char z[12];

              fmt_hz(a, sizeof(a), b->min_hz, 1000000, 1);
              fmt_hz(z, sizeof(z), b->max_hz, 1000000, 1);
              snprintf(right, sizeof(right), "%s-%s", a, z);
            }
          else
            {
              snprintf(right, sizeof(right), "%u-%u",
                       (unsigned)(b->min_hz / 1000),
                       (unsigned)(b->max_hz / 1000));
            }
        }
      else
        {
          const mr_preset_t *p = &mr_cfg.preset[idx2];

          if (p->hz == 0)
            {
              empty = true;
              snprintf(left, sizeof(left), "P%02d  empty", idx2 + 1);
              right[0] = 0;
            }
          else
            {
              snprintf(left, sizeof(left), "P%02d  %s", idx2 + 1, p->name);

              if (p->mode == MR_MODE_FM)
                {
                  {
                    char f[12];

                    fmt_hz(f, sizeof(f), p->hz, 1000000, 2);
                    snprintf(right, sizeof(right), "%s FM", f);
                  }
                }
              else
                {
                  {
                    char f[12];

                    fmt_hz(f, sizeof(f), p->hz, 1000, 2);
                    snprintf(right, sizeof(right), "%s %s", f,
                             p->mode == MR_MODE_AM ? "AM" :
                             p->mode == MR_MODE_LSB ? "LSB" : "USB");
                  }
                }
            }
        }

      if (sel)
        {
          mr_fill_round(8, ry, 296, rowh, 10, T->accent);
          mr_text(22, vcenter(ry, rowh, &mr_font_bodyb), &mr_font_bodyb,
                  left, T->on_accent);
          mr_text_r(292, vcenter(ry, rowh, &mr_font_bodyb), &mr_font_bodyb,
                    right, T->on_accent);
        }
      else
        {
          mr_fill_round(8, ry, 296, rowh, 10, T->card);
          mr_text(22, vcenter(ry, rowh, &mr_font_body), &mr_font_body, left,
                  empty ? T->text3 : T->text);
          mr_text_r(292, vcenter(ry, rowh, &mr_font_body), &mr_font_body,
                    right, T->text2);
        }
    }

  /* 스크롤바 */
  {
    int track_y = y0;
    int track_h = MR_LIST_ROWS * (rowh + gap) - gap;
    int bar_h = track_h * MR_LIST_ROWS / n;

    if (bar_h < 8) bar_h = 8;
    int bar_y = track_y + (track_h - bar_h) * mr_ui.list_top / (n - MR_LIST_ROWS > 0 ? n - MR_LIST_ROWS : 1);

    mr_fill_round(308, track_y, 3, track_h, 1, T->track);
    mr_fill_round(308, bar_y, 3, bar_h, 1, T->text3);
  }

  mr_text(12, 157, &mr_font_tiny, "hold: back", T->text3);
}

/* ---- 스캔 ---- */

static void draw_scan(void)
{
  char buf[32];

  mr_fill(0, 0, MR_W, MR_H, T->bg);

  mr_text(12, 10, &mr_font_title, "Auto scan", T->text);

  card(8, 40, 304, 70, 12);
  mr_text_c(MR_W / 2, 52, &mr_font_bodyb, mr_band_name(), T->accent);

  fmt_freq(buf, sizeof(buf));
  mr_text_c(MR_W / 2, 68, &mr_font_title, buf, T->text);

  {
    int prog = mr_scan_progress();
    int w = 272;

    mr_fill_round(24, 92, w, 6, 3, T->track);
    mr_fill_round(24, 92, w * prog / 100, 6, 3, T->accent);
  }

  snprintf(buf, sizeof(buf), "%d found", mr_scan_found());
  mr_text(12, 118, &mr_font_body, buf, T->text2);

  snprintf(buf, sizeof(buf), "%d%%", mr_scan_progress());
  mr_text_r(308, 118, &mr_font_body, buf, T->text2);

  mr_text_c(MR_W / 2, 150, &mr_font_tiny, "hold: stop", T->text3);
}

/* ---- 정보 ---- */

static void draw_about(void)
{
  mr_fill(0, 0, MR_W, MR_H, T->bg);
  mr_text(12, 10, &mr_font_title, "About", T->text);

  card(8, 40, 304, 108, 12);

  mr_text(24, 52, &mr_font_bodyb, "miniradio for NuttX", T->text);
  mr_text(24, 70, &mr_font_tiny, "Apache NuttX RTOS 12.x", T->text2);
  mr_text(24, 84, &mr_font_tiny, "ESP32-S3 N16R8 / SI4732-A10", T->text2);
  mr_text(24, 98, &mr_font_tiny, "ST7789 320x170 8-bit 8080", T->text2);
  mr_text(24, 112, &mr_font_tiny, "GNBD 2026 - MIT", T->text3);
  mr_text(24, 126, &mr_font_tiny, "typeface Liberation Sans (OFL)", T->text3);

  mr_text_c(MR_W / 2, 156, &mr_font_tiny, "click: back", T->text3);
}

static void draw_sleep(void)
{
  char clock[12];

  mr_fill(0, 0, MR_W, MR_H, 0x0000);
  mr_ui_clock_text(clock, sizeof(clock));
  mr_text_c(MR_W / 2, 74, &mr_font_digit, clock, 0x2104);
}


/* ---- 애드온 목록 ---- */

static void fmt_size(char *buf, size_t len, uint32_t bytes)
{
  if (bytes >= 1024)
    {
      snprintf(buf, len, "%lu.%luK", (unsigned long)(bytes / 1024),
               (unsigned long)((bytes % 1024) * 10 / 1024));
    }
  else
    {
      snprintf(buf, len, "%luB", (unsigned long)bytes);
    }
}

static void draw_addons(void)
{
  int n = mr_addon_count();
  int i;
  char right[24];

  mr_fill(0, 0, MR_W, MR_H, T->bg);
  mr_text(12, 10, &mr_font_title, "Add-ons", T->text);

  snprintf(right, sizeof(right), "%d", n);
  mr_text_r(308, 15, &mr_font_tiny, right, T->text2);

  if (n == 0)
    {
      mr_text_c(MR_W / 2, 72, &mr_font_body,
                "No add-ons in /flash/addons", T->text2);
      mr_text_c(MR_W / 2, 92, &mr_font_tiny,
                "copy *.lua there via the file manager", T->text3);
    }

  for (i = 0; i < MR_LIST_ROWS; i++)
    {
      int idx = mr_ui.addon_top + i;
      const mr_addon_t *a;
      int ry = 40 + i * (26 + 3);
      bool sel;

      if (idx >= n)
        {
          break;
        }

      a = mr_addon_at(idx);
      sel = (idx == mr_ui.addon_sel);

      if (a == NULL)
        {
          continue;
        }

      if (sel)
        {
          mr_fill_round(8, ry, 296, 26, 10, T->accent);
        }
      else
        {
          mr_fill_round(8, ry, 296, 26, 10, T->card);
        }

      text_ellipsis(22, vcenter(ry, 26, &mr_font_body), 180,
                    &mr_font_body, a->name,
                    sel ? T->on_accent : T->text);

      if (a->type == MR_ADDON_BACKGROUND)
        {
          snprintf(right, sizeof(right), "%s", a->enabled ? "BG ON" : "BG OFF");
        }
      else
        {
          snprintf(right, sizeof(right), "APP");
        }

      mr_text_r(292, vcenter(ry, 26, &mr_font_label), &mr_font_label, right,
                sel ? T->on_accent :
                (a->type == MR_ADDON_BACKGROUND && a->enabled ?
                 T->green : T->text2));

      if (!a->trusted)
        {
          mr_text_r(292 - mr_text_w(&mr_font_label, right) - 8,
                    vcenter(ry, 26, &mr_font_label), &mr_font_label, "!",
                    sel ? T->on_accent : T->orange);
        }
    }

  if (!mr_cfg.unknown_sources)
    {
      mr_text(12, 157, &mr_font_tiny, "unknown sources off", T->orange);
    }
  else
    {
      mr_text(12, 157, &mr_font_tiny, "hold: back", T->text3);
    }
}

/* ---- 파일 관리자 ---- */

static void draw_files(void)
{
  int has_up = strcmp(mr_ui.path, MR_FS_ADDONS) != 0;
  int n = mr_ui_file_count();
  int i;
  char right[24];
  char foot[48];

  mr_fill(0, 0, MR_W, MR_H, T->bg);
  mr_text(12, 10, &mr_font_title, "Files", T->text);

  {
    int pw = mr_text_w(&mr_font_tiny, mr_ui.path);

    if (pw > 190)
      {
        text_ellipsis(308 - 190, 15, 190, &mr_font_tiny, mr_ui.path, T->text3);
      }
    else
      {
        mr_text(308 - pw, 15, &mr_font_tiny, mr_ui.path, T->text3);
      }
  }

  for (i = 0; i < MR_LIST_ROWS; i++)
    {
      int row = mr_ui.file_top + i;
      int ry = 40 + i * (26 + 3);
      bool sel;
      const char *name;
      bool is_dir;

      if (row >= n + (has_up ? 1 : 0))
        {
          break;
        }

      sel = (row == mr_ui.file_sel);

      if (sel)
        {
          mr_fill_round(8, ry, 296, 26, 10, T->accent);
        }
      else
        {
          mr_fill_round(8, ry, 296, 26, 10, T->card);
        }

      if (has_up && row == 0)
        {
          name = "..";
          is_dir = true;
          right[0] = 0;
        }
      else
        {
          int idx = row - (has_up ? 1 : 0);

          name = mr_ui_file_name(idx);
          is_dir = mr_ui_file_is_dir(idx);

          if (is_dir)
            {
              snprintf(right, sizeof(right), "dir");
            }
          else
            {
              fmt_size(right, sizeof(right), mr_ui_file_size(idx));
            }
        }

      text_ellipsis(22, vcenter(ry, 26, &mr_font_body), 210,
                    &mr_font_body, name,
                    sel ? T->on_accent : T->text);

      if (right[0] != 0)
        {
          mr_text_r(292, vcenter(ry, 26, &mr_font_small), &mr_font_small,
                    right, sel ? T->on_accent : T->text2);
        }
    }

  if (n == 0 && !has_up)
    {
      mr_text_c(MR_W / 2, 80, &mr_font_body, "empty", T->text3);
    }

  snprintf(foot, sizeof(foot), "%d item%s   hold: up",
           n, n == 1 ? "" : "s");
  mr_text(12, 157, &mr_font_tiny, foot, T->text3);
}

/* ---- 확인 시트 ---- */

static void draw_confirm(void)
{
  int w = 268;
  int x = (MR_W - w) / 2;
  int y = 34;
  int h = 100;
  int by = y + h - 36;

  mr_fill_a(0, 0, MR_W, MR_H, 0x0000, 0x66);

  card(x, y, w, h, 12);

  text_ellipsis(x + 16, y + 12, w - 32, &mr_font_bodyb, mr_ui.cf_title,
                T->text);
  mr_text_c(MR_W / 2, y + 36, &mr_font_small, mr_ui.cf_msg, T->text2);

  {
    int bw = (w - 48) / 2;
    int bx = x + 16;
    int i;

    for (i = 0; i < 2; i++)
      {
        const char *label = (i == 0) ? "Delete" : "Cancel";
        bool sel = (mr_ui.cf_sel == (uint8_t)i);
        uint16_t fill = sel ? (i == 0 ? T->red : T->accent) : T->chip;
        uint16_t fg = sel ? T->on_accent : T->text;

        mr_fill_round(bx, by, bw, 26, 9, fill);
        mr_text_c(bx + bw / 2, by + 6, &mr_font_bodyb, label, fg);
        bx += bw + 16;
      }
  }
}

/* ---- 애드온 위 토스트 ---- */

void mr_draw_toast_overlay(void)
{
  T = mr_theme(mr_cfg.theme);
  draw_toast();
}


/* ---- Wi-Fi 목록 ---- */

static void draw_wifi(void)
{
  int y0 = 40;
  int rowh = 26;
  int gap = 3;
  int n = mr_wifi_scan_count();
  int i;

  mr_text(12, 9, &mr_font_title, "Wi-Fi", T->text);
  mr_text_r(308, 14, &mr_font_tiny, mr_wifi_state_str(), T->text2);

  if (mr_wifi_scanning())
    {
      mr_text_c(MR_W / 2, 74, &mr_font_body, "Scanning...", T->text2);
      mr_text_c(MR_W / 2, 96, &mr_font_tiny,
                "turn to browse networks", T->text3);
      return;
    }

  if (n < 1)
    {
      mr_text_c(MR_W / 2, 74, &mr_font_body, "No networks found", T->text2);
      mr_text_c(MR_W / 2, 96, &mr_font_tiny,
                "hold to rescan / go back", T->text3);
      return;
    }

  for (i = mr_ui.wifi_top; i < n && i < mr_ui.wifi_top + MR_LIST_ROWS; i++)
    {
      const mr_wifi_ap_t *ap = mr_wifi_scan_at(i);
      int ry = y0 + (i - mr_ui.wifi_top) * (rowh + gap);
      bool sel = (i == mr_ui.wifi_sel);
      char rssi[16];
      int level = 1;

      if (ap == NULL)
        {
          continue;
        }

      if (ap->rssi > -55) level = 4;
      else if (ap->rssi > -67) level = 3;
      else if (ap->rssi > -78) level = 2;

      mr_fill_round(8, ry, 304, rowh, 10, T->card);

      if (sel)
        {
          mr_stroke_round(8, ry, 304, rowh, 10, T->accent);
        }

      {
        char name[32];
        int maxw = 176;

        snprintf(name, sizeof(name), "%.31s", ap->ssid);
        text_ellipsis(20, vcenter(ry, rowh, &mr_font_body), maxw,
                      &mr_font_body, name, sel ? T->accent : T->text);
      }

      if (mr_wifi_has_saved() &&
          strcmp(ap->ssid, mr_wifi_saved_ssid()) == 0)
        {
          int w = mr_text_w(&mr_font_body, ap->ssid);

          if (w < 130)
            {
              mr_text(24 + w, vcenter(ry, rowh, &mr_font_tiny), &mr_font_tiny,
                      "saved", T->text3);
            }
        }

      snprintf(rssi, sizeof(rssi), "%d", ap->rssi);
      mr_text_r(272, vcenter(ry, rowh, &mr_font_tiny), &mr_font_tiny,
                rssi, T->text2);

      mr_icon_signal(276, ry + 9, 9, level, T->text2);

      if (ap->auth)
        {
          /* 작은 자물쇠 */
          mr_fill_round(299, ry + 12, 7, 5, 1, T->text3);
          mr_fill(300, ry + 10, 5, 1, T->text3);
          mr_fill(300, ry + 11, 1, 1, T->text3);
          mr_fill(304, ry + 11, 1, 1, T->text3);
        }
    }

  mr_text_c(MR_W / 2, 158, &mr_font_tiny,
            "press: connect   hold: back", T->text3);
}

/* ---- 공개 ---- */


void mr_draw_all(void)
{
  T = mr_theme(mr_cfg.theme);

  mr_fill(0, 0, MR_W, MR_H, T->bg);

  switch (mr_ui.view)
    {
      case VIEW_MAIN:
        draw_main();
        break;

      case VIEW_MENU:
        draw_menu();
        break;

      case VIEW_LIST:
        draw_list();
        break;

      case VIEW_SCAN:
        draw_scan();
        break;

      case VIEW_ABOUT:
        draw_about();
        break;

      case VIEW_SLEEP:
        draw_sleep();
        break;

      case VIEW_ADDONS:
        draw_addons();
        break;

      case VIEW_FILES:
        draw_files();
        break;

      case VIEW_CONFIRM:
        draw_files();
        draw_confirm();
        break;

      case VIEW_WIFI:
        draw_wifi();
        break;

      case VIEW_KEYBOARD:
        break;

      case VIEW_ADDON:
        break;

      default:
        draw_main();
        break;
    }

  draw_toast();
}

void mr_draw_boot(const char *line1, const char *line2, int progress)
{
  T = mr_theme(0);

  mr_fill(0, 0, MR_W, MR_H, T->bg);

  mr_text_c(MR_W / 2, 52, &mr_font_title, line1, T->text);

  if (line2)
    {
      mr_text_c(MR_W / 2, 76, &mr_font_tiny, line2, T->text2);
    }

  if (progress >= 0)
    {
      mr_fill_round(60, 100, 200, 4, 2, T->track);
      mr_fill_round(60, 100, 200 * progress / 100, 4, 2, T->accent);
    }
}
