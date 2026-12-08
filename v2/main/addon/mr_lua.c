/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 *
 * Lua 5.4 애드온 엔진.
 *
 *   - 애드온 하나가 스레드 하나를 갖는다(UI는 계속 돌아간다).
 *   - mr.* 모듈: 라디오 상태/제어, 화면, 입력, 파일, 그리고 Root 권한일 때
 *     SI4732 로우레벨·GPIO·I²C.
 *   - Korea ATS-Mini: 320x170 RGB565 프레임버퍼를 직접 그린다.
 */

#include <errno.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

#ifndef MR_SIM
#  include "esp_pthread.h"
#  include "esp_heap_caps.h"
#endif

#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"

#include "mr_lua.h"
#include "mr_fs.h"
#include "mr_ui.h"
#include "mr_gfx.h"
#include "mr_theme.h"
#include "mr_radio.h"
#include "mr_control.h"
#include "mr_store.h"
#include "mr_keyboard.h"
#include "mr_wifi.h"
#include "mr_net.h"
#include "ats_si4732.h"
#include "board.h"

/* ---- 세션 ---- */

typedef struct mr_lua_sess_s
{
  bool      used;
  bool      service;
  int       slot;
  volatile bool stop;
  volatile bool finished;
  bool      root_ok;
  char      name[MR_LUA_NAME_LEN];
  char      path[MR_FS_PATH_MAX];
  uint32_t  interval;
  pthread_t tid;
  pthread_mutex_t lock;
  mr_in_ev_t q[8];
  int       qh;
  int       qt;
  char      err[72];
  size_t    mem;
  lua_State *L;
} mr_lua_sess_t;

static mr_lua_sess_t s_app;
static mr_lua_sess_t s_svc[MR_LUA_MAX_SERVICES];

#define MR_LUA_MEM_LIMIT  (512 * 1024)
#define MR_LUA_STACK_SIZE (24 * 1024)
#define MR_LUA_SRC_MAX    (32 * 1024)

/* ---- Lua 상태 <-> 세션 ---- */

static mr_lua_sess_t *sess_of(lua_State *L)
{
  return *(mr_lua_sess_t **)lua_getextraspace(L);
}

/* ---- 할당자: 세션별 상한 ---- */

static void *lua_alloc(void *ud, void *ptr, size_t osize, size_t nsize)
{
  mr_lua_sess_t *s = (mr_lua_sess_t *)ud;
  size_t base = s->mem;
  void *np;

  if (ptr != NULL)
    {
      base = (base >= osize) ? base - osize : 0;
    }

  if (nsize == 0)
    {
      if (ptr != NULL)
        {
          free(ptr);
        }

      s->mem = base;
      return NULL;
    }

  if (base + nsize > MR_LUA_MEM_LIMIT)
    {
      return NULL;                    /* Lua가 메모리 오류로 처리한다 */
    }

  np = realloc(ptr, nsize);

  if (np != NULL)
    {
      s->mem = base + nsize;
    }

  return np;
}

/* ---- 권한 ---- */

static int deny(lua_State *L, const char *api, const char *why)
{
  mr_ui_toast("%s", why);
  lua_pushnil(L);
  lua_pushfstring(L, "%s: %s", why, api);
  return 2;
}

#define NEED_ROOT(L, api) \
  do \
    { \
      if (!sess_of(L)->root_ok) \
        { \
          return deny((L), (api), "root required"); \
        } \
    } \
  while (0)

#define NEED_SCREEN(L, api) \
  do \
    { \
      if (sess_of(L)->service) \
        { \
          return deny((L), (api), "app only"); \
        } \
    } \
  while (0)

/* 종료 요청이면 스크립트를 빠져나온다 */

static void check_exit(lua_State *L)
{
  if (sess_of(L)->stop)
    {
      luaL_error(L, "__exit");
    }
}

static void lua_hook(lua_State *L, lua_Debug *ar)
{
  (void)ar;

  if (sess_of(L)->stop)
    {
      luaL_error(L, "__exit");
    }
}

/* ---- 값 도우미 ---- */

static int clamp_i(int v, int lo, int hi)
{
  if (v < lo) return lo;
  if (v > hi) return hi;
  return v;
}

static bool truthy(lua_State *L, int idx)
{
  return lua_toboolean(L, idx) != 0;
}

/* ---- 라디오: 상태 ---- */

static int l_get_freq(lua_State *L)
{
  lua_pushinteger(L, (lua_Integer)mr_cfg.freq);
  return 1;
}

static int l_set_freq(lua_State *L)
{
  lua_Integer hz = luaL_checkinteger(L, 1);

  if (hz < 0)
    {
      hz = 0;
    }

  mr_tune_to((uint32_t)hz, false);
  mr_store_mark_dirty();
  mr_ui_invalidate();
  lua_pushinteger(L, (lua_Integer)mr_cfg.freq);
  return 1;
}

static int l_get_band(lua_State *L)
{
  lua_pushinteger(L, (lua_Integer)mr_cfg.band);
  lua_pushstring(L, mr_band_name());
  return 2;
}

static int l_get_band_name(lua_State *L)
{
  lua_pushstring(L, mr_band_name());
  return 1;
}

static int l_set_band(lua_State *L)
{
  int idx = (int)luaL_checkinteger(L, 1);

  if (idx < 0 || idx >= MR_BAND_COUNT)
    {
      lua_pushnil(L);
      lua_pushliteral(L, "band out of range");
      return 2;
    }

  mr_set_band(idx);
  mr_store_mark_dirty();
  mr_ui_invalidate();
  lua_pushinteger(L, (lua_Integer)mr_cfg.band);
  lua_pushstring(L, mr_band_name());
  return 2;
}

static int l_get_mode(lua_State *L)
{
  lua_pushinteger(L, (lua_Integer)mr_cfg.mode);
  lua_pushstring(L, mr_mode_badge((mr_mode_t)mr_cfg.mode));
  return 2;
}

static int l_set_mode(lua_State *L)
{
  int mode = -1;

  if (lua_isnumber(L, 1))
    {
      mode = (int)lua_tointeger(L, 1);
    }
  else if (lua_isstring(L, 1))
    {
      const char *s = lua_tostring(L, 1);

      if (strcasecmp(s, "fm") == 0) mode = MR_MODE_FM;
      else if (strcasecmp(s, "am") == 0) mode = MR_MODE_AM;
      else if (strcasecmp(s, "lsb") == 0) mode = MR_MODE_LSB;
      else if (strcasecmp(s, "usb") == 0) mode = MR_MODE_USB;
    }

  if (mode < MR_MODE_FM || mode > MR_MODE_USB)
    {
      lua_pushnil(L);
      lua_pushliteral(L, "mode must be 0..3 or FM/AM/LSB/USB");
      return 2;
    }

  mr_set_mode(mode);
  mr_store_mark_dirty();
  mr_ui_invalidate();
  lua_pushinteger(L, (lua_Integer)mr_cfg.mode);
  lua_pushstring(L, mr_mode_badge((mr_mode_t)mr_cfg.mode));
  return 2;
}

static int l_get_vol(lua_State *L)
{
  lua_pushinteger(L, (lua_Integer)mr_cfg.volume);
  return 1;
}

static int l_set_vol(lua_State *L)
{
  mr_set_volume((int)luaL_checkinteger(L, 1));
  mr_store_mark_dirty();
  lua_pushinteger(L, (lua_Integer)mr_cfg.volume);
  return 1;
}

static int l_get_rssi(lua_State *L)
{
  mr_rsq_t q;

  if (mr_radio_rsq(&q))
    {
      lua_pushinteger(L, q.rssi);
    }
  else
    {
      lua_pushinteger(L, 0);
    }

  return 1;
}

static int l_get_snr(lua_State *L)
{
  mr_rsq_t q;

  if (mr_radio_rsq(&q))
    {
      lua_pushinteger(L, q.snr);
    }
  else
    {
      lua_pushinteger(L, 0);
    }

  return 1;
}

static int l_seek(lua_State *L)
{
  int dir = (int)luaL_optinteger(L, 1, 1);

  mr_radio_seek(dir >= 0 ? 1 : -1);
  mr_store_mark_dirty();
  lua_pushinteger(L, (lua_Integer)mr_cfg.freq);
  return 1;
}

static int l_get_step(lua_State *L)
{
  lua_pushinteger(L, (lua_Integer)mr_step_hz());
  return 1;
}

static int l_set_step(lua_State *L)
{
  mr_class_t cls = mr_class_of((mr_mode_t)mr_cfg.mode);
  uint8_t n = 0;
  const uint32_t *tab = mr_steps(cls, &n);
  lua_Integer v = luaL_checkinteger(L, 1);
  int idx = -1;
  int i;

  for (i = 0; i < n; i++)
    {
      if ((lua_Integer)tab[i] == v)
        {
          idx = i;
          break;
        }
    }

  if (idx < 0 && v >= 0 && v < n)
    {
      idx = (int)v;
    }

  if (idx < 0)
    {
      lua_pushnil(L);
      lua_pushliteral(L, "step not in table");
      return 2;
    }

  mr_set_step_index(idx);
  mr_store_mark_dirty();
  lua_pushinteger(L, (lua_Integer)mr_step_hz());
  return 1;
}

static int l_get_bw(lua_State *L)
{
  lua_pushinteger(L, (lua_Integer)mr_cfg.bw_idx[mr_class_of(
                    (mr_mode_t)mr_cfg.mode)]);
  return 1;
}

static int l_set_bw(lua_State *L)
{
  mr_set_bw_index((int)luaL_checkinteger(L, 1));
  mr_store_mark_dirty();
  lua_pushinteger(L, (lua_Integer)mr_cfg.bw_idx[mr_class_of(
                    (mr_mode_t)mr_cfg.mode)]);
  return 1;
}

static int l_get_bfo(lua_State *L)
{
  lua_pushinteger(L, (lua_Integer)mr_cfg.bfo);
  return 1;
}

static int l_set_bfo(lua_State *L)
{
  mr_set_bfo((int)luaL_checkinteger(L, 1));
  mr_store_mark_dirty();
  lua_pushinteger(L, (lua_Integer)mr_cfg.bfo);
  return 1;
}

static int l_scan_ats(lua_State *L)
{
  mr_scan_begin();

  while (mr_scan_step())
    {
      check_exit(L);
      usleep(2000);
    }

  mr_store_mark_dirty();
  mr_ui_invalidate();
  lua_pushinteger(L, mr_scan_found());
  return 1;
}

static int l_get_mute(lua_State *L)
{
  lua_pushboolean(L, mr_cfg.mute != 0);
  return 1;
}

static int l_set_mute(lua_State *L)
{
  mr_set_mute(truthy(L, 1));
  mr_store_mark_dirty();
  lua_pushboolean(L, mr_cfg.mute != 0);
  return 1;
}

static int l_get_agc(lua_State *L)
{
  lua_pushinteger(L, mr_cfg.agc);
  return 1;
}

static int l_set_agc(lua_State *L)
{
  mr_set_agc((int)luaL_checkinteger(L, 1));
  mr_store_mark_dirty();
  lua_pushinteger(L, mr_cfg.agc);
  return 1;
}

static int l_get_avc(lua_State *L)
{
  lua_pushinteger(L, mr_cfg.avc);
  return 1;
}

static int l_set_avc(lua_State *L)
{
  mr_set_avc((int)luaL_checkinteger(L, 1));
  mr_store_mark_dirty();
  lua_pushinteger(L, mr_cfg.avc);
  return 1;
}

static int l_get_softmute(lua_State *L)
{
  lua_pushinteger(L, mr_cfg.softmute);
  return 1;
}

static int l_set_softmute(lua_State *L)
{
  mr_set_softmute((int)luaL_checkinteger(L, 1));
  mr_store_mark_dirty();
  lua_pushinteger(L, mr_cfg.softmute);
  return 1;
}

static int l_get_deemph(lua_State *L)
{
  lua_pushinteger(L, mr_cfg.deemph75 ? 75 : 50);
  return 1;
}

static int l_set_deemph(lua_State *L)
{
  bool us75;

  if (lua_isboolean(L, 1))
    {
      us75 = truthy(L, 1);
    }
  else
    {
      us75 = luaL_checkinteger(L, 1) == 75;
    }

  mr_set_deemph(us75);
  mr_store_mark_dirty();
  lua_pushinteger(L, mr_cfg.deemph75 ? 75 : 50);
  return 1;
}

static int l_get_stereo(lua_State *L)
{
  lua_pushboolean(L, mr_cfg.mono == 0);
  return 1;
}

static int l_set_stereo(lua_State *L)
{
  mr_set_stereo(truthy(L, 1));
  mr_store_mark_dirty();
  lua_pushboolean(L, mr_cfg.mono == 0);
  return 1;
}

static int l_get_rds(lua_State *L)
{
  char ps[9];
  char rt[65];

  memset(ps, 0, sizeof(ps));
  memset(rt, 0, sizeof(rt));

  if (!mr_radio_rds(ps, rt))
    {
      memcpy(ps, mr_ui.ps, sizeof(ps) - 1);
      memcpy(rt, mr_ui.rds_rt, sizeof(rt) - 1);
    }

  if (ps[0] == 0 && rt[0] == 0)
    {
      lua_pushnil(L);
      return 1;
    }

  lua_pushstring(L, ps);
  lua_pushstring(L, rt);
  return 2;
}

static int l_get_batt(lua_State *L)
{
  int mv = ats_mini_battery_mv();
  int pct;

  if (mv <= 0)
    {
      lua_pushnil(L);
      return 1;
    }

  if (mv >= 4000) pct = 100;
  else if (mv <= 3500) pct = 0;
  else if (mv >= 3900) pct = 90 + (mv - 3900) * 10 / 100;
  else pct = (mv - 3500) * 90 / 400;

  lua_pushinteger(L, mv);
  lua_pushinteger(L, pct);
  return 2;
}

/* ---- 프리셋 ---- */

static int l_preset_count(lua_State *L)
{
  int i;
  int used = 0;

  for (i = 0; i < MR_PRESET_SLOTS; i++)
    {
      if (mr_cfg.preset[i].hz != 0)
        {
          used++;
        }
    }

  lua_pushinteger(L, MR_PRESET_SLOTS);
  lua_pushinteger(L, used);
  return 2;
}

static int l_preset_get(lua_State *L)
{
  int i = (int)luaL_checkinteger(L, 1) - 1;      /* 1부터 센다 */

  if (i < 0 || i >= MR_PRESET_SLOTS || mr_cfg.preset[i].hz == 0)
    {
      lua_pushnil(L);
      return 1;
    }

  lua_newtable(L);
  lua_pushinteger(L, (lua_Integer)mr_cfg.preset[i].hz);
  lua_setfield(L, -2, "hz");
  lua_pushinteger(L, mr_cfg.preset[i].band);
  lua_setfield(L, -2, "band");
  lua_pushinteger(L, mr_cfg.preset[i].mode);
  lua_setfield(L, -2, "mode");
  lua_pushstring(L, mr_cfg.preset[i].name);
  lua_setfield(L, -2, "name");
  return 1;
}

static int l_preset_save(lua_State *L)
{
  int i = (int)luaL_checkinteger(L, 1) - 1;
  const char *name = luaL_optstring(L, 2, NULL);

  if (i < 0 || i >= MR_PRESET_SLOTS)
    {
      lua_pushnil(L);
      lua_pushliteral(L, "slot 1..32");
      return 2;
    }

  mr_preset_save_current(i);

  if (name != NULL && name[0] != 0)
    {
      snprintf(mr_cfg.preset[i].name, MR_NAME_LEN, "%s", name);
    }

  mr_store_mark_dirty();
  lua_pushboolean(L, 1);
  return 1;
}

static int l_preset_recall(lua_State *L)
{
  int i = (int)luaL_checkinteger(L, 1) - 1;

  if (i < 0 || i >= MR_PRESET_SLOTS || mr_cfg.preset[i].hz == 0)
    {
      lua_pushnil(L);
      lua_pushliteral(L, "empty preset");
      return 2;
    }

  mr_preset_recall(i);
  mr_store_mark_dirty();
  lua_pushinteger(L, (lua_Integer)mr_cfg.freq);
  return 1;
}

/* ---- 설정 저장 / 로우레벨 ---- */

static int l_save_settings(lua_State *L)
{
  NEED_ROOT(L, "save_settings");

  lua_pushboolean(L, mr_store_save());
  return 1;
}

static int l_si_set_prop(lua_State *L)
{
  int prop = (int)luaL_checkinteger(L, 1);
  int val = (int)luaL_checkinteger(L, 2);

  NEED_ROOT(L, "si_set_prop");

  if (prop < 0 || prop > 0xFFFF || val < 0 || val > 0xFFFF)
    {
      lua_pushnil(L);
      lua_pushliteral(L, "prop/value must be 0..65535");
      return 2;
    }

  lua_pushboolean(L, ats_si_set_prop((uint16_t)prop,
                                     (uint16_t)val) == ATS_SI_OK);
  return 1;
}

static int l_si_get_prop(lua_State *L)
{
  int prop = (int)luaL_checkinteger(L, 1);
  uint16_t val = 0;

  if (prop < 0 || prop > 0xFFFF)
    {
      lua_pushnil(L);
      return 1;
    }

  if (ats_si_get_prop((uint16_t)prop, &val) != ATS_SI_OK)
    {
      lua_pushnil(L);
      return 1;
    }

  lua_pushinteger(L, val);
  return 1;
}

static int l_get_brightness(lua_State *L)
{
  lua_pushinteger(L, mr_cfg.brightness);
  return 1;
}

static int l_set_brightness(lua_State *L)
{
  NEED_ROOT(L, "set_brightness");

  mr_set_brightness((int)luaL_checkinteger(L, 1));
  mr_store_mark_dirty();
  lua_pushinteger(L, mr_cfg.brightness);
  return 1;
}

static int l_get_theme(lua_State *L)
{
  lua_pushinteger(L, mr_cfg.theme);
  return 1;
}

static int l_set_theme(lua_State *L)
{
  mr_set_theme((int)luaL_checkinteger(L, 1));
  mr_store_mark_dirty();
  mr_ui_invalidate();
  lua_pushinteger(L, mr_cfg.theme);
  return 1;
}

static int l_power_off(lua_State *L)
{
  NEED_ROOT(L, "power_off");

  ats_mini_power_off();
  lua_pushboolean(L, 1);
  return 1;
}

/* ---- GPIO / I²C (Root 전용) ---- */

static bool pin_allowed(int pin)
{
  if (pin < 0 || pin > 48)
    {
      return false;
    }

  /* LCD(5..9, 38..48), SI4732(15..18), USB(19,20), 엔코더(1,2,21),
   * 부팅 스트래핑(0,3,45,46), SPI 플래시·PSRAM(26..37), 기타 보드 점유 핀 */

  switch (pin)
    {
      case 0: case 1: case 2: case 3: case 4:
      case 5: case 6: case 7: case 8: case 9: case 10:
      case 15: case 16: case 17: case 18: case 19: case 20: case 21:
        return false;

      default:
        break;
    }

  if (pin >= 26 && pin <= 48)
    {
      return false;
    }

  return true;
}

static int l_gpio_mode(lua_State *L)
{
  int pin = (int)luaL_checkinteger(L, 1);
  const char *mode = luaL_checkstring(L, 2);
  int m;

  NEED_ROOT(L, "gpio_mode");

  if (!pin_allowed(pin))
    {
      lua_pushnil(L);
      lua_pushfstring(L, "pin %s is reserved on this board", pin);
      mr_ui_toast("GPIO %d reserved", pin);
      return 2;
    }

  if (strcmp(mode, "in") == 0) m = ATS_GPIO_IN;
  else if (strcmp(mode, "out") == 0) m = ATS_GPIO_OUT;
  else if (strcmp(mode, "pullup") == 0) m = ATS_GPIO_PULLUP;
  else
    {
      lua_pushnil(L);
      lua_pushliteral(L, "mode must be 'in', 'out' or 'pullup'");
      return 2;
    }

  lua_pushboolean(L, ats_mini_gpio_config(pin, m) == 0);
  return 1;
}

static int l_gpio_read(lua_State *L)
{
  int pin = (int)luaL_checkinteger(L, 1);
  int v;

  NEED_ROOT(L, "gpio_read");

  if (!pin_allowed(pin))
    {
      lua_pushnil(L);
      lua_pushfstring(L, "pin %d is reserved on this board", pin);
      return 2;
    }

  v = ats_mini_gpio_read_pin(pin);

  if (v < 0)
    {
      lua_pushnil(L);
      return 1;
    }

  lua_pushinteger(L, v);
  return 1;
}

static int l_gpio_write(lua_State *L)
{
  int pin = (int)luaL_checkinteger(L, 1);
  int val = (int)luaL_optinteger(L, 2, 0);

  NEED_ROOT(L, "gpio_write");

  if (!pin_allowed(pin))
    {
      lua_pushnil(L);
      lua_pushfstring(L, "pin %d is reserved on this board", pin);
      mr_ui_toast("GPIO %d reserved", pin);
      return 2;
    }

  lua_pushboolean(L, ats_mini_gpio_write_pin(pin, val) == 0);
  return 1;
}

static int l_i2c_write(lua_State *L)
{
  int addr = (int)luaL_checkinteger(L, 1);
  uint8_t buf[32];
  size_t n;
  size_t i;

  NEED_ROOT(L, "i2c_write");

  luaL_checktype(L, 2, LUA_TTABLE);

  n = (size_t)lua_rawlen(L, 2);

  if (n == 0 || n > sizeof(buf))
    {
      lua_pushnil(L);
      lua_pushliteral(L, "byte table must hold 1..32 bytes");
      return 2;
    }

  for (i = 0; i < n; i++)
    {
      lua_rawgeti(L, 2, (lua_Integer)(i + 1));
      buf[i] = (uint8_t)(lua_tointeger(L, -1) & 0xFF);
      lua_pop(L, 1);
    }

  if (addr == ATS_SI_ADDR)
    {
      lua_pushnil(L);
      lua_pushliteral(L, "0x11 is the SI4732; use mr.si_set_prop");
      return 2;
    }

  if (addr < 0x08 || addr > 0x77)
    {
      lua_pushnil(L);
      lua_pushliteral(L, "address must be 0x08..0x77");
      return 2;
    }

  lua_pushboolean(L, ats_mini_i2c_xfer((uint8_t)addr, buf, n,
                                      NULL, 0) == 0);
  return 1;
}

static int l_i2c_read(lua_State *L)
{
  int addr = (int)luaL_checkinteger(L, 1);
  int len = (int)luaL_optinteger(L, 2, 1);
  uint8_t buf[32];
  char out[33];

  NEED_ROOT(L, "i2c_read");

  if (len < 1 || len > (int)sizeof(buf) || addr < 0x08 || addr > 0x77)
    {
      lua_pushnil(L);
      lua_pushliteral(L, "len 1..32, address 0x08..0x77");
      return 2;
    }

  if (ats_mini_i2c_xfer((uint8_t)addr, NULL, 0, buf, (size_t)len) != 0)
    {
      lua_pushnil(L);
      lua_pushliteral(L, "i2c read failed");
      return 2;
    }

  {
    int i;

    for (i = 0; i < len; i++)
      {
        out[i] = (char)buf[i];
      }

    out[len] = 0;
  }

  lua_pushlstring(L, out, (size_t)len);
  return 1;
}

/* ---- 화면 ---- */

static const mr_font_t *font_for(int size)
{
  if (size <= 8) return &mr_font_tiny;
  if (size <= 10) return &mr_font_small;
  if (size <= 12) return &mr_font_body;
  if (size <= 15) return &mr_font_title;
  return &mr_font_digit;
}

static int l_clear(lua_State *L)
{
  const mr_theme_t *t = mr_theme(mr_cfg.theme);
  uint16_t c = (uint16_t)luaL_optinteger(L, 1, t->bg);

  NEED_SCREEN(L, "clear");

  mr_disp_lock();
  mr_fill(0, 0, MR_W, MR_H, c);
  mr_disp_unlock();
  return 0;
}

static int l_rect(lua_State *L)
{
  int x = (int)luaL_checkinteger(L, 1);
  int y = (int)luaL_checkinteger(L, 2);
  int w = (int)luaL_checkinteger(L, 3);
  int h = (int)luaL_checkinteger(L, 4);
  int c = (int)luaL_checkinteger(L, 5);
  int r = (int)luaL_optinteger(L, 6, 0);

  NEED_SCREEN(L, "rect");

  mr_disp_lock();

  if (r > 0)
    {
      mr_fill_round(x, y, w, h, r, (uint16_t)c);
    }
  else
    {
      mr_fill(x, y, w, h, (uint16_t)c);
    }

  mr_disp_unlock();
  return 0;
}

static int l_text(lua_State *L)
{
  int x = (int)luaL_checkinteger(L, 1);
  int y = (int)luaL_checkinteger(L, 2);
  const char *s = luaL_checkstring(L, 3);
  int c = (int)luaL_checkinteger(L, 4);
  int size = (int)luaL_optinteger(L, 5, 12);

  NEED_SCREEN(L, "text");

  mr_disp_lock();
  mr_text(x, y, font_for(size), s, (uint16_t)c);
  mr_disp_unlock();
  return 0;
}

static int l_line(lua_State *L)
{
  int x1 = (int)luaL_checkinteger(L, 1);
  int y1 = (int)luaL_checkinteger(L, 2);
  int x2 = (int)luaL_checkinteger(L, 3);
  int y2 = (int)luaL_checkinteger(L, 4);
  int c = (int)luaL_checkinteger(L, 5);

  NEED_SCREEN(L, "line");

  mr_disp_lock();
  mr_line(x1, y1, x2, y2, (uint16_t)c);
  mr_disp_unlock();
  return 0;
}

static int l_circle(lua_State *L)
{
  int cx = (int)luaL_checkinteger(L, 1);
  int cy = (int)luaL_checkinteger(L, 2);
  int r = (int)luaL_checkinteger(L, 3);
  int c = (int)luaL_checkinteger(L, 4);

  NEED_SCREEN(L, "circle");

  mr_disp_lock();
  mr_circle(cx, cy, r, (uint16_t)c);
  mr_disp_unlock();
  return 0;
}

static int l_fill_circle(lua_State *L)
{
  int cx = (int)luaL_checkinteger(L, 1);
  int cy = (int)luaL_checkinteger(L, 2);
  int r = (int)luaL_checkinteger(L, 3);
  int c = (int)luaL_checkinteger(L, 4);

  NEED_SCREEN(L, "fill_circle");

  mr_disp_lock();
  mr_fill_circle(cx, cy, r, (uint16_t)c);
  mr_disp_unlock();
  return 0;
}

static int l_pixel(lua_State *L)
{
  int x = (int)luaL_checkinteger(L, 1);
  int y = (int)luaL_checkinteger(L, 2);
  int c = (int)luaL_checkinteger(L, 3);

  NEED_SCREEN(L, "pixel");

  mr_disp_lock();
  mr_pixel(x, y, (uint16_t)c);
  mr_disp_unlock();
  return 0;
}

static int l_flush(lua_State *L)
{
  NEED_SCREEN(L, "flush");

  mr_disp_lock();
  mr_ui_flush_dirty();
  mr_disp_unlock();
  return 0;
}

static int l_toast(lua_State *L)
{
  const char *s = luaL_checkstring(L, 1);

  mr_ui_toast("%s", s);
  return 0;
}

/* ---- 입력·시간·로그 ---- */

static int l_poll_input(lua_State *L)
{
  mr_lua_sess_t *s = sess_of(L);
  mr_in_ev_t ev = MR_IN_NONE;

  if (s->service)
    {
      lua_pushnil(L);
      return 1;
    }

  pthread_mutex_lock(&s->lock);

  if (s->qh != s->qt)
    {
      ev = s->q[s->qh];
      s->qh = (s->qh + 1) & 7;
    }

  pthread_mutex_unlock(&s->lock);

  if (ev == MR_IN_NONE)
    {
      check_exit(L);
      lua_pushnil(L);
      return 1;
    }

  switch (ev)
    {
      case MR_IN_LEFT:  lua_pushliteral(L, "left");  break;
      case MR_IN_RIGHT: lua_pushliteral(L, "right"); break;
      case MR_IN_CLICK: lua_pushliteral(L, "click"); break;
      default:          lua_pushliteral(L, "long");  break;
    }

  lua_pushinteger(L, ev == MR_IN_LEFT ? -1 : 1);
  return 2;
}

static int l_millis(lua_State *L)
{
  lua_pushinteger(L, (lua_Integer)mr_millis());
  return 1;
}

static int l_sleep(lua_State *L)
{
  int ms = (int)luaL_checkinteger(L, 1);

  if (ms < 0)
    {
      ms = 0;
    }

  if (ms > 600000)
    {
      ms = 600000;
    }

  while (ms > 0)
    {
      int step = ms > 10 ? 10 : ms;

      check_exit(L);
      usleep((useconds_t)step * 1000u);
      ms -= step;
    }

  return 0;
}

static int l_exit(lua_State *L)
{
  sess_of(L)->stop = true;
  luaL_error(L, "__exit");
  return 0;
}

static void base_name(const char *path, char *out, size_t len)
{
  const char *p = strrchr(path, '/');
  size_t n;

  p = (p != NULL) ? p + 1 : path;
  n = strlen(p);

  if (n > 4 && strcmp(p + n - 4, ".lua") == 0)
    {
      n -= 4;
    }

  if (n >= len)
    {
      n = len - 1;
    }

  memcpy(out, p, n);
  out[n] = 0;
}

static int l_log(lua_State *L)
{
  mr_lua_sess_t *s = sess_of(L);
  const char *msg = luaL_checkstring(L, 1);
  char name[MR_LUA_NAME_LEN];
  char path[MR_FS_PATH_MAX];
  char line[512];
  uint32_t ms = mr_millis();

  base_name(s->path, name, sizeof(name));
  snprintf(path, sizeof(path), MR_FS_ADDONS "/%s.log", name);
  snprintf(line, sizeof(line), "%lu.%03lu %s\n",
           (unsigned long)(ms / 1000), (unsigned long)(ms % 1000), msg);

  mr_fs_append(path, line, strlen(line));
  return 0;
}

/* ---- 파일 ---- */

static const char *arg_path(lua_State *L, int idx, char *out, size_t len)
{
  const char *rel = luaL_checkstring(L, idx);
  const char *full = mr_fs_resolve(rel, out, len);

  if (full == NULL)
    {
      luaL_error(L, "path escapes /flash");
      return NULL;
    }

  if (!sess_of(L)->root_ok)
    {
      size_t n = strlen(MR_FS_ADDONS);

      if (strncmp(full, MR_FS_ADDONS, n) != 0 ||
          (full[n] != 0 && full[n] != '/'))
        {
          luaL_error(L, "root required: %s", rel);
          return NULL;
        }

      if (strstr(full, "/.trust") != NULL ||
          strstr(full, "/.enabled") != NULL)
        {
          luaL_error(L, "root required: %s", rel);
          return NULL;
        }
    }

  return full;
}

typedef struct
{
  lua_State *L;
  int        n;
} list_acc_t;

static void list_cb(void *arg, const char *name, uint32_t size, bool is_dir)
{
  list_acc_t *a = (list_acc_t *)arg;
  size_t n = strlen(name);
  bool is_lua = !is_dir && n > 4 && strcmp(name + n - 4, ".lua") == 0;

  lua_newtable(a->L);
  lua_pushstring(a->L, name);
  lua_setfield(a->L, -2, "name");
  lua_pushinteger(a->L, (lua_Integer)size);
  lua_setfield(a->L, -2, "size");
  lua_pushboolean(a->L, is_dir);
  lua_setfield(a->L, -2, "dir");
  lua_pushboolean(a->L, is_lua);
  lua_setfield(a->L, -2, "lua");
  lua_rawseti(a->L, -2, ++a->n);
}

static int l_fs_list(lua_State *L)
{
  char full[MR_FS_PATH_MAX];
  const char *rel = luaL_optstring(L, 1, MR_FS_ADDONS);
  list_acc_t acc;

  if (strcmp(rel, MR_FS_ADDONS) != 0 && strcmp(rel, "") != 0)
    {
      arg_path(L, 1, full, sizeof(full));
    }
  else
    {
      snprintf(full, sizeof(full), "%s", MR_FS_ADDONS);
    }

  acc.L = L;
  acc.n = 0;

  lua_newtable(L);
  mr_fs_list(full, list_cb, &acc, 48);
  return 1;
}

static int l_fs_read(lua_State *L)
{
  char full[MR_FS_PATH_MAX];
  char *buf;
  int n;

  arg_path(L, 1, full, sizeof(full));

  buf = malloc(MR_LUA_SRC_MAX);

  if (buf == NULL)
    {
      lua_pushnil(L);
      lua_pushliteral(L, "out of memory");
      return 2;
    }

  n = mr_fs_read(full, buf, MR_LUA_SRC_MAX);

  if (n < 0)
    {
      free(buf);
      lua_pushnil(L);
      lua_pushliteral(L, "cannot read");
      return 2;
    }

  lua_pushlstring(L, buf, (size_t)n);
  free(buf);
  return 1;
}

static int l_fs_write(lua_State *L)
{
  char full[MR_FS_PATH_MAX];
  const char *data = luaL_checkstring(L, 2);
  size_t len = lua_rawlen(L, 2);

  arg_path(L, 1, full, sizeof(full));

  lua_pushboolean(L, mr_fs_write(full, data, len) == 0);
  return 1;
}

static int l_fs_append(lua_State *L)
{
  char full[MR_FS_PATH_MAX];
  const char *data = luaL_checkstring(L, 2);
  size_t len = lua_rawlen(L, 2);

  arg_path(L, 1, full, sizeof(full));

  lua_pushboolean(L, mr_fs_append(full, data, len) == 0);
  return 1;
}

static int l_fs_size(lua_State *L)
{
  char full[MR_FS_PATH_MAX];

  arg_path(L, 1, full, sizeof(full));
  lua_pushinteger(L, mr_fs_size(full));
  return 1;
}

static int l_fs_remove(lua_State *L)
{
  char full[MR_FS_PATH_MAX];

  arg_path(L, 1, full, sizeof(full));
  lua_pushboolean(L, mr_fs_remove(full) == 0);
  return 1;
}

static int l_fs_mkdir(lua_State *L)
{
  char full[MR_FS_PATH_MAX];

  arg_path(L, 1, full, sizeof(full));
  lua_pushboolean(L, mr_fs_mkdir(full) == 0);
  return 1;
}

/* ---- 색 ---- */

static int l_rgb(lua_State *L)
{
  int r = (int)luaL_checkinteger(L, 1);
  int g = (int)luaL_checkinteger(L, 2);
  int b = (int)luaL_checkinteger(L, 3);

  lua_pushinteger(L, (lua_Integer)mr_rgb((uint8_t)clamp_i(r, 0, 255),
                                         (uint8_t)clamp_i(g, 0, 255),
                                         (uint8_t)clamp_i(b, 0, 255)));
  return 1;
}


/* ---- 네트워크 · 키보드 ---- */

static int l_wifi_status(lua_State *L)
{
  lua_newtable(L);
  lua_pushboolean(L, mr_wifi_enabled());
  lua_setfield(L, -2, "enabled");
  lua_pushboolean(L, mr_wifi_connected());
  lua_setfield(L, -2, "connected");
  lua_pushstring(L, mr_wifi_state_str());
  lua_setfield(L, -2, "state");
  lua_pushstring(L, mr_wifi_has_saved() ? mr_wifi_saved_ssid() : "");
  lua_setfield(L, -2, "ssid");
  lua_pushstring(L, mr_wifi_connected() ? mr_wifi_ip() : "");
  lua_setfield(L, -2, "ip");
  lua_pushinteger(L, mr_wifi_connected() ? mr_wifi_rssi() : 0);
  lua_setfield(L, -2, "rssi");
  return 1;
}

static int l_http_get(lua_State *L)
{
  const char *url = luaL_checkstring(L, 1);
  int timeout = (int)luaL_optinteger(L, 2, MR_HTTP_DEFAULT_TIMEOUT_MS);
  char *buf;
  int status = 0;

  if (timeout < 1000) timeout = 1000;
  if (timeout > 30000) timeout = 30000;

  buf = malloc(MR_HTTP_MAX_BODY);

  if (buf == NULL)
    {
      lua_pushnil(L);
      lua_pushliteral(L, "out of memory");
      return 2;
    }

  if (mr_http_get(url, buf, MR_HTTP_MAX_BODY, &status, timeout) != 0)
    {
      free(buf);
      lua_pushnil(L);
      lua_pushliteral(L, "http request failed");
      return 2;
    }

  lua_pushlstring(L, buf, strlen(buf));
  lua_pushinteger(L, status);
  free(buf);
  return 2;
}

static int l_input_text(lua_State *L)
{
  const char *title = luaL_optstring(L, 1, "Input");
  const char *initial = luaL_optstring(L, 2, "");
  bool password = lua_toboolean(L, 3) != 0;
  char out[MR_KB_TEXT_MAX + 1];

  NEED_SCREEN(L, "input_text");

  if (mr_keyboard_prompt_blocking(title, initial, password, out, sizeof(out),
                                  120000))
    {
      lua_pushstring(L, out);
      return 1;
    }

  lua_pushnil(L);
  lua_pushliteral(L, "cancelled");
  return 2;
}

/* ---- 함수 표 ---- */

static const luaL_Reg mr_funcs[] =
{
  { "get_freq",       l_get_freq },
  { "set_freq",       l_set_freq },
  { "get_band",       l_get_band },
  { "get_band_name",  l_get_band_name },
  { "set_band",       l_set_band },
  { "get_mode",       l_get_mode },
  { "set_mode",       l_set_mode },
  { "get_vol",        l_get_vol },
  { "set_vol",        l_set_vol },
  { "get_rssi",       l_get_rssi },
  { "get_snr",        l_get_snr },
  { "seek",           l_seek },
  { "get_step",       l_get_step },
  { "set_step",       l_set_step },
  { "get_bw",         l_get_bw },
  { "set_bw",         l_set_bw },
  { "get_bfo",        l_get_bfo },
  { "set_bfo",        l_set_bfo },
  { "scan_ats",       l_scan_ats },
  { "get_mute",       l_get_mute },
  { "set_mute",       l_set_mute },
  { "get_agc",        l_get_agc },
  { "set_agc",        l_set_agc },
  { "get_avc",        l_get_avc },
  { "set_avc",        l_set_avc },
  { "get_softmute",   l_get_softmute },
  { "set_softmute",   l_set_softmute },
  { "get_deemph",     l_get_deemph },
  { "set_deemph",     l_set_deemph },
  { "get_stereo",     l_get_stereo },
  { "set_stereo",     l_set_stereo },
  { "get_rds",        l_get_rds },
  { "get_batt",       l_get_batt },

  { "preset_count",   l_preset_count },
  { "preset_get",     l_preset_get },
  { "preset_save",    l_preset_save },
  { "preset_recall",  l_preset_recall },

  { "save_settings",  l_save_settings },
  { "si_set_prop",    l_si_set_prop },
  { "si_get_prop",    l_si_get_prop },
  { "get_brightness", l_get_brightness },
  { "set_brightness", l_set_brightness },
  { "get_theme",      l_get_theme },
  { "set_theme",      l_set_theme },
  { "power_off",      l_power_off },

  { "gpio_mode",      l_gpio_mode },
  { "gpio_read",      l_gpio_read },
  { "gpio_write",     l_gpio_write },
  { "i2c_write",      l_i2c_write },
  { "i2c_read",       l_i2c_read },

  { "clear",          l_clear },
  { "rect",           l_rect },
  { "text",           l_text },
  { "line",           l_line },
  { "circle",         l_circle },
  { "fill_circle",    l_fill_circle },
  { "pixel",          l_pixel },
  { "toast",          l_toast },
  { "flush",          l_flush },

  { "poll_input",     l_poll_input },
  { "millis",         l_millis },
  { "sleep",          l_sleep },
  { "exit",           l_exit },
  { "log",            l_log },
  { "rgb",            l_rgb },

  { "fs_list",        l_fs_list },
  { "fs_read",        l_fs_read },
  { "fs_write",       l_fs_write },
  { "fs_append",      l_fs_append },
  { "fs_size",        l_fs_size },
  { "fs_remove",      l_fs_remove },
  { "fs_mkdir",       l_fs_mkdir },

  { "wifi_status",    l_wifi_status },
  { "http_get",       l_http_get },
  { "input_text",     l_input_text },

  { NULL, NULL }
};

static void set_int(lua_State *L, const char *name, lua_Integer v)
{
  lua_pushinteger(L, v);
  lua_setfield(L, -2, name);
}

static void register_mr(lua_State *L)
{
  const mr_theme_t *t = mr_theme(mr_cfg.theme);

  luaL_newlib(L, mr_funcs);

  set_int(L, "COLOR_BG",      t->bg);
  set_int(L, "COLOR_CARD",    t->card);
  set_int(L, "COLOR_CHIP",    t->chip);
  set_int(L, "COLOR_TEXT",    t->text);
  set_int(L, "COLOR_TEXT2",   t->text2);
  set_int(L, "COLOR_TEXT3",   t->text3);
  set_int(L, "COLOR_ACCENT",  t->accent);
  set_int(L, "COLOR_LINE",    t->line);
  set_int(L, "COLOR_TRACK",   t->track);
  set_int(L, "COLOR_GREEN",   t->green);
  set_int(L, "COLOR_ORANGE",  t->orange);
  set_int(L, "COLOR_RED",     t->red);
  set_int(L, "COLOR_WHITE",   0xFFFF);
  set_int(L, "COLOR_BLACK",   0x0000);

  set_int(L, "SCREEN_W", MR_W);
  set_int(L, "SCREEN_H", MR_H);

  lua_setglobal(L, "mr");
}

/* ---- 스레드 ---- */

static void wait_ms(mr_lua_sess_t *s, uint32_t ms)
{
  while (ms > 0 && !s->stop)
    {
      uint32_t step = ms > 20 ? 20 : ms;

      usleep((useconds_t)step * 1000u);
      ms -= step;
    }
}

static bool load_script(lua_State *L, const char *path, char *err, size_t len)
{
  char *buf = malloc(MR_LUA_SRC_MAX);
  int n;

  if (buf == NULL)
    {
      snprintf(err, len, "out of memory");
      return false;
    }

  n = mr_fs_read(path, buf, MR_LUA_SRC_MAX);

  if (n <= 0)
    {
      free(buf);
      snprintf(err, len, "cannot read %.48s", path);
      return false;
    }

  if (luaL_loadbuffer(L, buf, (size_t)n, path) != LUA_OK)
    {
      snprintf(err, len, "%s", lua_tostring(L, -1));
      lua_pop(L, 1);
      free(buf);
      return false;
    }

  free(buf);
  return true;
}

static void record_error(mr_lua_sess_t *s, lua_State *L)
{
  const char *msg = lua_tostring(L, -1);

  if (msg == NULL)
    {
      msg = "script error";
    }

  /* mr.exit()는 luaL_error("__exit")로 빠져나온다(메시지에 위치가 붙는다) */

  if (strstr(msg, "__exit") != NULL)
    {
      lua_pop(L, 1);
      return;
    }

  snprintf(s->err, sizeof(s->err), "%s", msg);
  printf("lua[%s]: %s\n", s->name, msg);
  lua_pop(L, 1);

  /* 줄바꿈은 토스트에 넣지 않는다 */

  {
    char *nl = strchr(s->err, '\n');

    if (nl != NULL)
      {
        *nl = 0;
      }
  }
}

static void *script_thread(void *arg)
{
  mr_lua_sess_t *s = (mr_lua_sess_t *)arg;
  lua_State *L;

  L = lua_newstate(lua_alloc, s);

  if (L == NULL)
    {
      snprintf(s->err, sizeof(s->err), "lua: out of memory");
      s->finished = true;
      return NULL;
    }

  s->L = L;
  *(mr_lua_sess_t **)lua_getextraspace(L) = s;

  luaL_requiref(L, "_G", luaopen_base, 1);
  lua_pop(L, 1);
  luaL_requiref(L, LUA_TABLIBNAME, luaopen_table, 1);
  lua_pop(L, 1);
  luaL_requiref(L, LUA_STRLIBNAME, luaopen_string, 1);
  lua_pop(L, 1);
  luaL_requiref(L, LUA_MATHLIBNAME, luaopen_math, 1);
  lua_pop(L, 1);
  luaL_requiref(L, LUA_UTF8LIBNAME, luaopen_utf8, 1);
  lua_pop(L, 1);
  luaL_requiref(L, LUA_COLIBNAME, luaopen_coroutine, 1);
  lua_pop(L, 1);

  register_mr(L);

  lua_sethook(L, lua_hook, LUA_MASKCOUNT, 100000);

  if (!load_script(L, s->path, s->err, sizeof(s->err)))
    {
      printf("lua[%s]: %s\n", s->name, s->err);
      s->finished = true;
      return NULL;
    }

  if (s->service)
    {
      if (lua_pcall(L, 0, 0, 0) != LUA_OK)
        {
          record_error(s, L);
        }
      else
        {
          lua_getglobal(L, "on_tick");

          if (!lua_isfunction(L, -1))
            {
              snprintf(s->err, sizeof(s->err), "on_tick() missing");
              lua_pop(L, 1);
            }
          else
            {
              lua_pop(L, 1);

              while (!s->stop)
                {
                  lua_getglobal(L, "on_tick");

                  if (lua_pcall(L, 0, 0, 0) != LUA_OK)
                    {
                      record_error(s, L);

                      if (s->err[0] != 0)
                        {
                          break;
                        }

                      continue;
                    }

                  wait_ms(s, s->interval);
                }
            }
        }
    }
  else
    {
      if (lua_pcall(L, 0, 0, 0) != LUA_OK)
        {
          record_error(s, L);
        }
      else
        {
          lua_getglobal(L, "main");

          if (lua_isfunction(L, -1))
            {
              if (lua_pcall(L, 0, 0, 0) != LUA_OK)
                {
                  record_error(s, L);
                }
            }
          else
            {
              lua_pop(L, 1);
            }
        }
    }

  if (s->err[0] != 0)
    {
      mr_ui_toast("ERR: %s", s->err);
    }

  lua_close(L);
  s->L = NULL;
  s->finished = true;
  return NULL;
}

static bool thread_start(mr_lua_sess_t *s)
{
  pthread_attr_t attr;
  bool ok;

  pthread_mutex_init(&s->lock, NULL);
  s->qh = s->qt = 0;
  s->stop = false;
  s->finished = false;
  s->err[0] = 0;
  s->used = true;
  s->mem = 0;

  pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, MR_LUA_STACK_SIZE);

#ifndef MR_SIM
  {
    esp_pthread_cfg_t cfg = esp_pthread_get_default_config();

    cfg.stack_size       = MR_LUA_STACK_SIZE;
    cfg.stack_alloc_caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
    cfg.thread_name      = "mr_lua";
    esp_pthread_set_cfg(&cfg);
  }
#endif

  ok = pthread_create(&s->tid, &attr, script_thread, s) == 0;
  pthread_attr_destroy(&attr);

#ifndef MR_SIM
  {
    /* 다음 pthread는 기본 설정으로 */
    esp_pthread_cfg_t def = esp_pthread_get_default_config();
    esp_pthread_set_cfg(&def);
  }
#endif

  if (!ok)
    {
      s->used = false;
      snprintf(s->err, sizeof(s->err), "cannot start script thread");
    }

  return ok;
}

/* ---- 실행형 ---- */

bool mr_lua_app_start(const char *path, const char *name, bool root_ok)
{
  if (s_app.used)
    {
      if (!s_app.finished)
        {
          return false;
        }

      pthread_join(s_app.tid, NULL);
      pthread_mutex_destroy(&s_app.lock);
      s_app.used = false;
    }

  memset(&s_app, 0, sizeof(s_app));
  s_app.service = false;
  s_app.root_ok = root_ok;
  snprintf(s_app.path, sizeof(s_app.path), "%s", path);
  snprintf(s_app.name, sizeof(s_app.name), "%s", name);

  return thread_start(&s_app);
}

void mr_lua_app_stop(void)
{
  s_app.stop = true;
}

bool mr_lua_app_running(void)
{
  return s_app.used && !s_app.finished;
}

const char *mr_lua_app_name(void)
{
  return s_app.name;
}

void mr_lua_app_input(mr_in_ev_t ev)
{
  int next;

  if (!s_app.used)
    {
      return;
    }

  pthread_mutex_lock(&s_app.lock);
  next = (s_app.qt + 1) & 7;

  if (next != s_app.qh)
    {
      s_app.q[s_app.qt] = ev;
      s_app.qt = next;
    }

  pthread_mutex_unlock(&s_app.lock);
}

void mr_lua_app_pump(void)
{
  if (!s_app.used || !s_app.finished)
    {
      return;
    }

  pthread_join(s_app.tid, NULL);
  pthread_mutex_destroy(&s_app.lock);
  s_app.used = false;
}

const char *mr_lua_last_error(void)
{
  int i;

  if (s_app.used && s_app.err[0] != 0)
    {
      return s_app.err;
    }

  for (i = 0; i < MR_LUA_MAX_SERVICES; i++)
    {
      if (s_svc[i].used && s_svc[i].err[0] != 0)
        {
          return s_svc[i].err;
        }
    }

  return "";
}

/* ---- 백그라운드형 ---- */

bool mr_lua_service_start(int slot, const char *path, const char *name,
                          uint32_t interval_ms, bool root_ok)
{
  mr_lua_sess_t *s;

  if (slot < 0 || slot >= MR_LUA_MAX_SERVICES)
    {
      return false;
    }

  s = &s_svc[slot];

  if (s->used)
    {
      if (!s->finished)
        {
          return false;
        }

      pthread_join(s->tid, NULL);
      pthread_mutex_destroy(&s->lock);
      s->used = false;
    }

  memset(s, 0, sizeof(*s));
  s->service = true;
  s->slot = slot;
  s->root_ok = root_ok;
  s->interval = interval_ms > 0 ? interval_ms : 250;
  snprintf(s->path, sizeof(s->path), "%s", path);
  snprintf(s->name, sizeof(s->name), "%s", name);

  return thread_start(s);
}

void mr_lua_service_stop(int slot)
{
  if (slot < 0 || slot >= MR_LUA_MAX_SERVICES)
    {
      return;
    }

  s_svc[slot].stop = true;
}

void mr_lua_service_stop_all(void)
{
  int i;

  for (i = 0; i < MR_LUA_MAX_SERVICES; i++)
    {
      mr_lua_service_stop(i);
    }
}

bool mr_lua_service_running(int slot)
{
  if (slot < 0 || slot >= MR_LUA_MAX_SERVICES)
    {
      return false;
    }

  return s_svc[slot].used && !s_svc[slot].finished;
}

const char *mr_lua_service_name(int slot)
{
  if (slot < 0 || slot >= MR_LUA_MAX_SERVICES)
    {
      return "";
    }

  return s_svc[slot].name;
}

void mr_lua_services_pump(void)
{
  int i;

  for (i = 0; i < MR_LUA_MAX_SERVICES; i++)
    {
      mr_lua_sess_t *s = &s_svc[i];

      if (s->used && s->finished)
        {
          pthread_join(s->tid, NULL);
          pthread_mutex_destroy(&s->lock);
          s->used = false;
        }
    }
}
