/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 *
 * PC 시뮬레이터: 같은 UI/그래픽/라디오 모델 소스를 호스트에서 돌려
 * 각 화면을 PPM 파일로 떠 둔다. 패널·I²C·ADC는 가짜로 채운다.
 * 목적은 배치와 글자 크기를 실제 픽셀로 확인하는 것이다.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ats_lcd.h"
#include "ats_si4732.h"
#include "ats_mini_board.h"
#include "mr_draw.h"
#include "mr_gfx.h"
#include "mr_radio.h"
#include "mr_store.h"
#include "mr_ui.h"

/* ---- LCD: 캔버스 ---- */

static uint16_t g_canvas[MR_W * MR_H];

void ats_lcd_init(void)
{
  memset(g_canvas, 0, sizeof(g_canvas));
}

void ats_lcd_fill(uint16_t color)
{
  int i;

  for (i = 0; i < MR_W * MR_H; i++)
    {
      g_canvas[i] = color;
    }
}

void ats_lcd_flush(int x, int y, int w, int h, const uint16_t *px, int stride)
{
  int row, col;

  for (row = 0; row < h; row++)
    {
      for (col = 0; col < w; col++)
        {
          int dx = x + col;
          int dy = y + row;

          if (dx >= 0 && dy >= 0 && dx < MR_W && dy < MR_H)
            {
              g_canvas[dy * MR_W + dx] = px[row * stride + col];
            }
        }
    }
}

static void dump_ppm(const char *path)
{
  FILE *f = fopen(path, "wb");

  if (!f)
    {
      perror(path);
      return;
    }

  fprintf(f, "P6\n%d %d\n255\n", MR_W, MR_H);

  for (int i = 0; i < MR_W * MR_H; i++)
    {
      uint16_t c = g_canvas[i];
      unsigned char px[3];

      px[0] = (unsigned char)((c >> 11) & 0x1F);
      px[0] = (unsigned char)((px[0] * 255 + 15) / 31);
      px[1] = (unsigned char)((c >> 5) & 0x3F);
      px[1] = (unsigned char)((px[1] * 255 + 31) / 63);
      px[2] = (unsigned char)(c & 0x1F);
      px[2] = (unsigned char)((px[2] * 255 + 15) / 31);

      fwrite(px, 1, 3, f);
    }

  fclose(f);
  printf("frame: %s\n", path);
}

/* ---- 보드 서비스 가짜 구현 ---- */

void ats_mini_radio_power(bool on) { (void)on; }
void ats_mini_si_reset(void) { }
void ats_mini_amp_enable(bool on) { (void)on; }
void ats_mini_audio_mute(bool mute) { (void)mute; }
void ats_mini_backlight(uint8_t percent) { (void)percent; }
void ats_mini_power_off(void) { }

static uint8_t g_enc;

uint8_t ats_mini_enc_pins(void)
{
  return g_enc;
}

int ats_mini_battery_mv(void)
{
  return 3860;
}

static uint8_t g_nv[4096];
static bool g_nv_valid;

int ats_mini_nv_read(void *buf, size_t len)
{
  if (!g_nv_valid)
    {
      return -1;
    }

  memcpy(buf, g_nv, len);
  return 0;
}

int ats_mini_nv_write(const void *buf, size_t len)
{
  memcpy(g_nv, buf, len);
  g_nv_valid = true;
  return 0;
}

/* ---- SI4732 가짜 ---- */

static uint32_t g_fake_hz = 97500000;

int ats_si_open(void) { return 0; }
void ats_si_close(void) { }
int ats_si_power_up(int func, bool patch) { (void)func; (void)patch; return 0; }
int ats_si_power_down(void) { return 0; }
int ats_si_rev(ats_si_rev_t *out) { out->pn = 0x32; out->fw_major = 2;
                                    out->fw_minor = 0; out->chip_rev = 0;
                                    return 0; }
int ats_si_ssb_prepare(uint8_t bw) { (void)bw; return 0; }
int ats_si_fm_tune(uint32_t hz) { g_fake_hz = hz; return 0; }
int ats_si_am_tune(uint32_t hz, uint8_t sb) { (void)sb; g_fake_hz = hz;
                                              return 0; }
int ats_si_set_prop(uint16_t p, uint16_t v) { (void)p; (void)v; return 0; }
int ats_si_get_prop(uint16_t p, uint16_t *v) { (void)p; *v = 0; return 0; }
int ats_si_volume(uint8_t v) { (void)v; return 0; }
int ats_si_hard_mute(bool m) { (void)m; return 0; }
int ats_si_fm_bw(uint8_t c) { (void)c; return 0; }
int ats_si_am_bw(uint8_t c, bool lf) { (void)c; (void)lf; return 0; }
int ats_si_ssb_bw(uint8_t c) { (void)c; return 0; }
int ats_si_deemph(bool u) { (void)u; return 0; }
int ats_si_softmute(uint8_t a, bool am) { (void)a; (void)am; return 0; }
int ats_si_am_avc(uint8_t g) { (void)g; return 0; }
int ats_si_agc(int8_t i) { (void)i; return 0; }
int ats_si_agc_am(int8_t i) { (void)i; return 0; }
int ats_si_mono(bool m) { (void)m; return 0; }
int ats_si_bfo(int16_t hz) { (void)hz; return 0; }
int ats_si_rds_enable(bool on) { (void)on; return 0; }
int ats_si_seek(bool up, bool fm, uint32_t b, uint32_t t, uint32_t s,
                uint8_t r, uint8_t n)
{ (void)up; (void)fm; (void)b; (void)t; (void)s; (void)r; (void)n;
  return 0; }
int ats_si_tune_status(bool fm, uint32_t *hz, bool *stc)
{ (void)fm; if (hz) *hz = g_fake_hz; if (stc) *stc = true; return 0; }
int ats_si_int_status(uint8_t *raw) { *raw = 0; return 0; }
int ats_si_rds_status(ats_si_rds_t *out) { (void)out; return -1; }

int ats_si_fm_rsq(ats_si_rsq_t *out)
{
  memset(out, 0, sizeof(*out));
  out->valid = true;
  out->stereo = true;
  out->rssi = 46;
  out->snr = 21;
  out->multipath = 10;
  out->offset = 0;
  return 0;
}

int ats_si_am_rsq(ats_si_rsq_t *out)
{
  memset(out, 0, sizeof(*out));
  out->valid = true;
  out->rssi = 38;
  out->snr = 14;
  return 0;
}

/* ---- 시나리오 ---- */

static uint32_t g_now;

static void next_page(void)
{
  static const uint8_t rows[MR_MENU_PAGES] = { 4, 5, 6, 4, 6 };

  mr_ui.row = (int8_t)(rows[mr_ui.page] - 1);
  mr_ui_encoder(1);
}

static void prev_page(void)
{
  mr_ui.row = 0;
  mr_ui_encoder(-1);
}

static void preset_demo(void)
{
  static const struct
  {
    uint32_t hz;
    uint8_t band;
    uint8_t mode;
    const char *name;
  } demo[6] =
  {
    { 93100000, 0, MR_MODE_FM,  "KBS 1FM"    },
    { 97500000, 0, MR_MODE_FM,  "MBC FM4U"   },
    { 107700000, 0, MR_MODE_FM, "EBS FM"     },
    { 1008000, 1, MR_MODE_AM,   "KBS 1R"     },
    { 9650000, 3, MR_MODE_AM,   "Radio K"    },
    { 3573000, 5, MR_MODE_LSB,  "80m CW"     },
  };

  for (int i = 0; i < 6; i++)
    {
      mr_cfg.preset[i].hz = demo[i].hz;
      mr_cfg.preset[i].band = demo[i].band;
      mr_cfg.preset[i].mode = demo[i].mode;
      snprintf(mr_cfg.preset[i].name, MR_NAME_LEN, "%s", demo[i].name);
    }
}

static void dump_now(const char *name)
{
  char path[64];

  snprintf(path, sizeof(path), "%s.ppm", name);
  dump_ppm(path);
}

static void settle(void)
{
  int i;

  for (i = 0; i < 60; i++)
    {
      g_now += 10;
      mr_ui_tick(g_now);
    }
}

static void shoot(const char *name)
{
  char path[64];

  settle();
  snprintf(path, sizeof(path), "%s.ppm", name);
  dump_ppm(path);
}

int main(void)
{
  memset(&mr_cfg, 0, sizeof(mr_cfg));
  mr_settings_defaults();
  g_nv_valid = false;

  ats_lcd_init();
  mr_ui_init();

  mr_draw_boot("miniradio", "NuttX on ESP32-S3", 60);
  mr_ui_flush_all();
  dump_now("01-boot");

  mr_radio_open();

  /* 방송 RDS 예시 */
  memcpy(mr_ui.ps, "KBS 1FM ", 9);
  snprintf(mr_ui.rds_rt, sizeof(mr_ui.rds_rt),
           "Classic FM 93.1 - news at 8");

  shoot("02-main-fm");

  /* 빠른 설정 칩 포커스: VOL까지 다섯 번 */
  for (int i = 0; i < 5; i++)
    {
      mr_ui_click();
    }

  shoot("03-main-volume-focus");

  /* 다시 포커스 해제 */
  mr_ui_click();
  mr_ui_longpress();          /* 메뉴 */
  settle();
  shoot("04-menu-radio");

  next_page();                /* Tune */
  shoot("05-menu-tune");

  next_page();                /* Audio */
  shoot("06-menu-audio");

  next_page();                /* Display */
  shoot("07-menu-display");

  next_page();                /* System */
  shoot("08-menu-system");

  /* Presets 목록 */
  prev_page();
  prev_page();
  prev_page();                /* Tune (마지막 줄 = Presets) */
  preset_demo();
  mr_ui.row = 4;
  mr_ui_click();
  shoot("09-presets");

  /* band 목록 */
  mr_ui_longpress();          /* 메뉴로 */
  mr_ui.page = 0;
  mr_ui.row = 0;
  mr_ui_click();              /* Band 조정 시작 */
  mr_ui_encoder(-1);
  shoot("10-menu-band-adjust");

  /* 메인으로 돌아가 단파 SSB */
  mr_ui.page = 0;
  mr_ui.row = 0;
  mr_ui.adjust = false;
  mr_ui_longpress();          /* 메인 */
  mr_band_select(5);          /* 80m */
  mr_cfg.mode = MR_MODE_LSB;
  mr_cfg.freq = 3573000;
  memcpy(mr_ui.ps, "", 1);
  shoot("11-main-ssb");

  /* 다크 테마 */
  mr_cfg.theme = 1;
  mr_band_select(0);
  mr_band_select(0);
  mr_cfg.freq = 93100000;
  memcpy(mr_ui.ps, "MBC FM4U", 9);
  shoot("12-main-dark");

  /* 스캔 */
  mr_cfg.theme = 0;
  mr_ui.prev_view = VIEW_MAIN;
  mr_ui.view = VIEW_SCAN;
  mr_scan_begin();
  for (int i = 0; i < 40; i++)
    {
      mr_scan_step();
    }

  shoot("13-scan");

  /* About */
  mr_ui.view = VIEW_ABOUT;
  shoot("14-about");

  printf("done: %u ms of virtual time\n", g_now);
  return 0;
}
