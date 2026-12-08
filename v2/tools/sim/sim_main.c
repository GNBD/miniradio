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
#include <fcntl.h>
#include <unistd.h>

#include "ats_lcd.h"
#include "ats_si4732.h"
#include "board.h"
#include "mr_draw.h"
#include "mr_gfx.h"
#include "mr_addon.h"
#include "mr_fs.h"
#include "mr_lua.h"
#include "mr_radio.h"
#include "mr_store.h"
#include "mr_ui.h"
#include "mr_keyboard.h"
#include "mr_wifi.h"
#include "mr_net.h"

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
  (void)stride;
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

int ats_mini_gpio_config(int pin, int mode) { (void)pin; (void)mode; return 0; }
int ats_mini_gpio_read_pin(int pin) { return pin > 0 ? 1 : 0; }
int ats_mini_gpio_write_pin(int pin, int value)
{ (void)pin; (void)value; return 0; }
int ats_mini_i2c_xfer(uint8_t addr, const void *wr, size_t wrlen,
                      void *rd, size_t rdlen)
{ (void)addr; (void)wr; (void)wrlen; (void)rd; (void)rdlen; return 0; }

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
  static const uint8_t rows[MR_MENU_PAGES] = { 4, 5, 6, 4, 11, 5 };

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

static void toast_clear(void)
{
  mr_ui.toast[0] = 0;
  mr_ui.toast_until = 0;
  mr_ui_invalidate();
}

static void shoot(const char *name)
{
  char path[64];

  mr_ui_invalidate();      /* 화면 상태를 직접 바꾼 경우를 위해 */
  settle();

  /* 화면 갱신은 실제로도 30 fps로 계속 돈다. 애드온 스크립트가 늦게 flush해도
   * 마지막 프레임이 UI 상태를 반영하도록 몇 프레임 더 돌린다. */

  usleep(30000);

  for (int i = 0; i < 3; i++)
    {
      g_now += 33;
      mr_ui_tick(g_now);
      usleep(20000);
    }

  snprintf(path, sizeof(path), "%s.ppm", name);
  dump_ppm(path);
}

/* mr.* API 자기 검사: 결과를 애드온 로그 파일에 남기고 여기서 읽어 출력한다. */

static void selftest(void)
{
  static const char src[] =
    "-- @type app\n"
    "-- @name selftest\n"
    "\n"
    "function main()\n"
    "  local res = {}\n"
    "  local function chk(name, ok)\n"
    "    res[#res + 1] = (ok and \"PASS \" or \"FAIL \") .. name\n"
    "  end\n"
    "  chk(\"freq>0\", mr.get_freq() > 0)\n"
    "  mr.set_band(1)\n"
    "  chk(\"band(\" .. mr.get_band() .. \")\", mr.get_band() == 1)\n"
    "  local f0 = mr.get_freq()\n"
    "  mr.set_freq(f0)\n"
    "  local f1 = mr.get_freq()\n"
    "  mr.set_freq(f1)\n"
    "  chk(\"set_freq\", mr.get_freq() == f1)\n"
    "  mr.set_vol(20)\n"
    "  chk(\"vol\", mr.get_vol() == 20)\n"
    "  local fcur = mr.get_freq()\n"
    "  mr.preset_save(1, \"test\")\n"
    "  local p = mr.preset_get(1)\n"
    "  chk(\"preset\", p ~= nil and p.hz == fcur and p.name == \"test\")\n"
    "  mr.set_band(0)\n"
    "  mr.preset_recall(1)\n"
    "  chk(\"recall\", mr.get_freq() == fcur and mr.get_band() == 1)\n"
    "  chk(\"batt\", mr.get_batt() ~= nil)\n"
    "  chk(\"fs_write\", mr.fs_write(\"addons/tmp.txt\", \"hi\"))\n"
    "  chk(\"fs_read\", mr.fs_read(\"addons/tmp.txt\") == \"hi\")\n"
    "  chk(\"fs_remove\", mr.fs_remove(\"addons/tmp.txt\"))\n"
    "  chk(\"root deny\", mr.si_set_prop(1, 2) == nil)\n"
    "  chk(\"gpio guard\", mr.gpio_mode(5, \"in\") == nil)\n"
    "  chk(\"i2c guard\", mr.i2c_write(0x11, { 1 }) == nil)\n"
    "  local w = mr.wifi_status()\n"
    "  chk(\"wifi_status\", w ~= nil and w.ssid == \"GNBD-Lab\" and w.connected == true)\n"
    "  local body, code = mr.http_get(\"http://example.com/\")\n"
    "  chk(\"http_get\", body ~= nil and code == 200 and string.find(body, \"sim%-ok\") ~= nil)\n"
    "  chk(\"input_text f\", type(mr.input_text) == \"function\")\n"
    "  local name = mr.input_text(\"Name\", \"\")\n"
    "  chk(\"input_text\", name == \"abc\")\n"
    "  mr.log(table.concat(res, \"; \"))\n"
    "end\n";

  char path[96];
  char line[4096];
  int idx;
  int fd;
  int n;

  snprintf(path, sizeof(path), "%s/selftest.lua", MR_FS_ADDONS);
  mr_fs_write(path, src, strlen(src));

  mr_cfg.unknown_sources = 1;
  mr_addon_scan();
  idx = mr_addon_find("selftest.lua");

  if (idx < 0 || !mr_addon_launch(idx))
    {
      printf("selftest: cannot run\n");
      return;
    }

  mr_ui.view = VIEW_ADDON;

  {
    int typed = 0;

    for (int i = 0; i < 300; i++)
      {
        g_now += 20;
        mr_ui_tick(g_now);

        if (typed == 0 && mr_keyboard_active())
          {
            mr_keyboard_input(10, 0);  mr_keyboard_input(0, 1);   /* a */
            mr_keyboard_input(14, 0);  mr_keyboard_input(0, 1);   /* b */
            mr_keyboard_input(-2, 0);  mr_keyboard_input(0, 1);   /* c */
            typed = 1;
          }

        if (typed == 1 && mr_keyboard_active())
          {
            /* c(22)에서 OK(31)로 이동 */
            mr_keyboard_input(9, 0);

            mr_keyboard_input(0, 1);  /* OK */
            typed = 2;
          }

        usleep(20000);

      }

  }

  mr_addon_app_request_exit();

  for (int i = 0; i < 20; i++)
    {
      g_now += 20;
      mr_ui_tick(g_now);
      usleep(10000);
    }

  snprintf(path, sizeof(path), "%s/selftest.log", MR_FS_ADDONS);
  fd = open(path, O_RDONLY);

  if (fd < 0)
    {
      printf("selftest: no log\n");
      return;
    }

  n = read(fd, line, sizeof(line) - 1);
  close(fd);

  if (n <= 0)
    {
      printf("selftest: empty log\n");
      return;
    }

  line[n] = 0;
  printf("selftest: %s", line);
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
  mr_ui.row = 7;              /* Add-ons / Files / Unknown sources / Root */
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

  /* ---- 애드온 / 파일 관리자 ---- */

  mr_ui.view = VIEW_MAIN;
  mr_fs_mount();                        /* flash/addons + 예제 생성 */
  mr_addon_scan();

  mr_ui.view = VIEW_ADDONS;
  mr_ui.addon_sel = 0;
  mr_ui.addon_top = 0;
  shoot("15-addons");

  /* 서드파티 파일을 넣고, Unknown sources OFF 상태에서 실행 시도 */
  {
    static const char third[] =
      "-- @type app\n-- @name My tool\n\nfunction main()\n"
      "  mr.clear(mr.COLOR_BG)\n  mr.text(20, 60, \"hello\", mr.COLOR_TEXT, 15)\n"
      "  mr.flush()\n  mr.sleep(100000)\nend\n";

    char path[96];

    snprintf(path, sizeof(path), "%s/tools.lua", MR_FS_ADDONS);
    mr_fs_write(path, third, strlen(third));
  }

  mr_addon_scan();

  {
    int idx = mr_addon_find("tools.lua");

    if (idx >= 0)
      {
        mr_ui.addon_sel = (int16_t)idx;
      }
  }

  mr_ui_click();                        /* 차단 + 토스트 */
  shoot("16-addons-unknown-off");
  toast_clear();

  /* 파일 관리자 */
  toast_clear();
  mr_ui_files_reload(MR_FS_ADDONS);
  mr_ui.view = VIEW_FILES;
  mr_ui.file_sel = 0;
  shoot("17-files");

  /* 삭제 확인 시트: 텍스트 파일 하나를 고른다 */
  {
    static const char note[] = "band plan notes\n";
    char path[96];

    snprintf(path, sizeof(path), "%s/notes.txt", MR_FS_ADDONS);
    mr_fs_write(path, note, strlen(note));
  }

  mr_ui_files_reload(MR_FS_ADDONS);

  for (int i = 0; i < mr_ui_file_count(); i++)
    {
      if (strcmp(mr_ui_file_name(i), "notes.txt") == 0)
        {
          mr_ui.file_sel = (int16_t)i;
          break;
        }
    }

  toast_clear();
  mr_ui_click();
  shoot("18-files-confirm");

  /* 실행형 애드온 실제 실행: signal.lua */
  {
    int idx = mr_addon_find("signal.lua");

    mr_ui.view = VIEW_ADDONS;

    if (idx >= 0 && mr_addon_launch(idx))
      {
        mr_ui.view = VIEW_ADDON;

        for (int i = 0; i < 40; i++)
          {
            g_now += 20;
            mr_ui_tick(g_now);
            usleep(20000);
          }
      }
  }

  shoot("19-addon-signal");

  mr_addon_app_request_exit();
  for (int i = 0; i < 20; i++)
    {
      g_now += 20;
      mr_ui_tick(g_now);
      usleep(10000);
    }

  /* Root 없이 로우레벨 API를 부르면 거부 + 토스트 */
  mr_cfg.unknown_sources = 1;
  mr_cfg.root_enabled = 0;

  {
    static const char low[] =
      "-- @type app\n-- @name Low level test\n\nfunction main()\n"
      "  local ok, err = mr.si_set_prop(0x0001, 0x1234)\n"
      "  mr.clear(mr.COLOR_BG)\n"
      "  mr.text(20, 50, \"root off: low-level api\", mr.COLOR_TEXT, 12)\n"
      "  mr.text(20, 72, tostring(err), mr.COLOR_ORANGE, 12)\n"
      "  mr.flush()\n  mr.sleep(100000)\nend\n";
    char path[96];

    snprintf(path, sizeof(path), "%s/lowlevel.lua", MR_FS_ADDONS);
    mr_fs_write(path, low, strlen(low));
  }

  mr_addon_scan();
  mr_ui.view = VIEW_ADDONS;

  {
    int idx = mr_addon_find("lowlevel.lua");

    if (idx >= 0 && mr_addon_launch(idx))
      {
        mr_ui.view = VIEW_ADDON;

        for (int i = 0; i < 20; i++)
          {
            g_now += 20;
            mr_ui_tick(g_now);
            usleep(20000);
          }
      }
  }

  shoot("20-root-required");

  mr_addon_app_request_exit();
  for (int i = 0; i < 20; i++)
    {
      g_now += 20;
      mr_ui_tick(g_now);
      usleep(10000);
    }

  /* 백그라운드 서비스: 켜면 on_tick이 돌고 토스트가 뜬다 */
  mr_cfg.unknown_sources = 0;
  mr_ui.view = VIEW_MAIN;
  mr_cfg.band = 0;
  mr_cfg.mode = MR_MODE_FM;
  mr_cfg.freq = 93100000;
  memcpy(mr_ui.ps, "KBS 1FM ", 9);
  snprintf(mr_ui.rds_rt, sizeof(mr_ui.rds_rt),
           "Classic FM 93.1 - news at 8");
  toast_clear();

  {
    int idx = mr_addon_find("watch.lua");

    if (idx >= 0)
      {
        mr_addon_launch(idx);           /* 서비스 켜기 */
      }
  }

  for (int i = 0; i < 60; i++)
    {
      g_now += 20;
      mr_ui_tick(g_now);
      usleep(20000);
    }

  shoot("21-service-toast");

  mr_lua_service_stop_all();
  for (int i = 0; i < 20; i++)
    {
      g_now += 20;
      mr_ui_tick(g_now);
      usleep(10000);
    }

  /* ---- Network 페이지 / Wi-Fi 목록 / 키보드 ---- */

  mr_ui.view = VIEW_MENU;
  mr_ui.page = 5;
  mr_ui.row = 0;
  mr_ui.adjust = false;
  toast_clear();
  shoot("22-menu-network");

  mr_ui.view = VIEW_WIFI;
  mr_ui.wifi_sel = 0;
  mr_ui.wifi_top = 0;
  shoot("23-wifi-list");

  mr_keyboard_open("Wi-Fi password", "", MR_KB_PASSWORD, NULL, NULL);
  mr_ui.prev_view = VIEW_WIFI;
  mr_ui.view = VIEW_KEYBOARD;
  mr_gfx_dirty_all();
  mr_keyboard_input(3, 0);
  mr_keyboard_input(0, 1);
  mr_keyboard_input(1, 0);
  mr_keyboard_input(0, 1);
  shoot("24-keyboard");

  /* 기호 레이어 */
  mr_keyboard_close(false);
  mr_keyboard_open("Wi-Fi password", "123", MR_KB_NUMBER, NULL, NULL);
  mr_ui.view = VIEW_KEYBOARD;
  mr_gfx_dirty_all();
  shoot("25-keyboard-symbols");

  mr_keyboard_close(false);
  mr_ui.view = VIEW_MAIN;

  selftest();

  printf("done: %u ms of virtual time\n", g_now);
  return 0;
}
