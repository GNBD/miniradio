/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 *
 * 라디오 모델 구현. 대역 테이블·스텝·프리셋·설정 순환은 miniradio와 같은
 * 값을 쓰고, 실제 칩 제어는 drv/ats_si4732.c로 넘긴다.
 */
#include <nuttx/config.h>

#include <stdio.h>
#include <string.h>
#include <unistd.h>

#ifndef MR_SIM
#  include <nuttx/config.h>
#endif

#include "mr_radio.h"
#include <arch/board/ats_mini_board.h>
#include "ats_si4732.h"

mr_settings_t mr_cfg;

/* ---- 대역 테이블 (miniradio components/band/band.c) ---- */

const mr_band_t mr_band_table[MR_BAND_COUNT] =
{
  { "VHF",  MR_MODE_FM,   64000000, 108000000,  100000, false },
  { "MW",   MR_MODE_AM,     520000,   1710000,    9000, false },
  { "LW",   MR_MODE_AM,     153000,    279000,    9000, false },
  { "SW",   MR_MODE_AM,    2300000,  26100000,    5000, false },
  { "160m", MR_MODE_LSB,   1800000,   2000000,    1000, true  },
  { "80m",  MR_MODE_LSB,   3500000,   4000000,    1000, true  },
  { "40m",  MR_MODE_LSB,   7000000,   7300000,    1000, true  },
  { "30m",  MR_MODE_USB,  10100000,  10150000,    1000, true  },
  { "20m",  MR_MODE_USB,  14000000,  14350000,    1000, true  },
  { "17m",  MR_MODE_USB,  18068000,  18168000,    1000, true  },
  { "15m",  MR_MODE_USB,  21000000,  21450000,    1000, true  },
  { "12m",  MR_MODE_USB,  24890000,  24990000,    1000, true  },
  { "10m",  MR_MODE_USB,  28000000,  29700000,    1000, true  },
  { "CB",   MR_MODE_AM,   26965000,  27405000,    1000, true  },
};

const uint32_t mr_fm_steps[]  = { 50000, 100000 };
const uint32_t mr_am_steps[]  = { 1000, 5000, 9000, 10000 };
const uint32_t mr_ssb_steps[] = { 10, 100, 1000, 5000, 10000 };
const uint8_t  mr_fm_step_count  = 2;
const uint8_t  mr_am_step_count  = 4;
const uint8_t  mr_ssb_step_count = 5;

/* ---- 내부 상태 ---- */

static bool     s_open;
static bool     s_ssb_loaded;
static bool     s_tune_due;
static uint32_t s_tune_at;
static uint32_t s_scan_hz;
static int      s_scan_n;
static int      s_scan_saved;

static char     s_ps[9];
static char     s_rt[65];
static uint8_t  s_ps_ok[8];
static uint8_t  s_rt_ok[64];
static bool     s_rds_dirty;

/* ---- 질의 ---- */

mr_class_t mr_class_of(mr_mode_t mode)
{
  if (mode == MR_MODE_FM)
    {
      return MR_CLASS_FM;
    }

  return (mode == MR_MODE_AM) ? MR_CLASS_AM : MR_CLASS_SSB;
}

const char *mr_mode_name(mr_mode_t mode)
{
  switch (mode)
    {
      case MR_MODE_FM:  return "FM";
      case MR_MODE_AM:  return "AM";
      case MR_MODE_LSB: return "LSB";
      default:          return "USB";
    }
}

const char *mr_mode_badge(mr_mode_t mode)
{
  return mr_mode_name(mode);
}

const uint32_t *mr_steps(mr_class_t cls, uint8_t *count)
{
  switch (cls)
    {
      case MR_CLASS_FM:
        *count = mr_fm_step_count;
        return mr_fm_steps;

      case MR_CLASS_AM:
        *count = mr_am_step_count;
        return mr_am_steps;

      default:
        *count = mr_ssb_step_count;
        return mr_ssb_steps;
    }
}

uint32_t mr_step_hz(void)
{
  uint8_t n;
  uint8_t idx = mr_cfg.step_idx[mr_class_of((mr_mode_t)mr_cfg.mode)];
  const uint32_t *tbl = mr_steps(mr_class_of((mr_mode_t)mr_cfg.mode), &n);

  if (idx >= n)
    {
      idx = 0;
    }

  return tbl[idx];
}

uint32_t mr_band_min(void)
{
  int b = mr_cfg.band;

  if (b < 0 || b >= MR_BAND_COUNT)
    {
      b = 0;
    }

  return mr_band_table[b].min_hz;
}

uint32_t mr_band_max(void)
{
  int b = mr_cfg.band;

  if (b < 0 || b >= MR_BAND_COUNT)
    {
      b = 0;
    }

  return mr_band_table[b].max_hz;
}

const char *mr_band_name(void)
{
  int b = mr_cfg.band;

  if (b < 0 || b >= MR_BAND_COUNT)
    {
      b = 0;
    }

  return mr_band_table[b].name;
}

int mr_band_index_for_freq(uint32_t hz)
{
  int best = -1;
  uint32_t best_span = 0xFFFFFFFFu;
  int i;

  for (i = 0; i < MR_BAND_COUNT; i++)
    {
      const mr_band_t *b = &mr_band_table[i];

      if (hz < b->min_hz || hz > b->max_hz)
        {
          continue;
        }

      uint32_t span = b->max_hz - b->min_hz;

      if (span < best_span || (span == best_span && b->ham &&
                               !mr_band_table[best].ham))
        {
          best = i;
          best_span = span;
        }
    }

  return best;
}

/* ---- 설정 기본값 ---- */

void mr_settings_defaults(void)
{
  int i;

  memset(&mr_cfg, 0, sizeof(mr_cfg));

  mr_cfg.band = 0;
  mr_cfg.mode = MR_MODE_FM;
  mr_cfg.freq = 97500000;
  mr_cfg.step_idx[0] = 1;      /* FM 100 kHz */
  mr_cfg.step_idx[1] = 2;      /* AM 9 kHz */
  mr_cfg.step_idx[2] = 1;      /* SSB 100 Hz */
  mr_cfg.bw_idx[0] = 0;        /* FM AUTO */
  mr_cfg.bw_idx[1] = 3;        /* AM 2.0k */
  mr_cfg.bw_idx[2] = 0;        /* SSB 1.2k */
  mr_cfg.bfo = 0;
  mr_cfg.volume = 40;
  mr_cfg.mute = 0;
  mr_cfg.rds = 1;
  mr_cfg.mono = 0;
  mr_cfg.deemph75 = 1;
  mr_cfg.agc = -1;
  mr_cfg.avc = 60;
  mr_cfg.softmute = 4;
  mr_cfg.brightness = 100;
  mr_cfg.theme = 0;
  mr_cfg.hour24 = 1;
  mr_cfg.squelch = 0;
  mr_cfg.batt_cal = 0;

  for (i = 0; i < MR_BAND_COUNT; i++)
    {
      mr_cfg.band_mem[i] = mr_band_table[i].min_hz;
    }

  mr_cfg.band_mem[0] = 97500000;
  mr_cfg.band_mem[1] = 1008000;
  mr_cfg.band_mem[2] = 198000;
  mr_cfg.band_mem[3] = 9650000;
  mr_cfg.band_mem[5] = 3600000;
  mr_cfg.band_mem[8] = 14074000;
  mr_cfg.band_mem[13] = 27000000;
}

/* ---- 튜닝 ---- */

static uint32_t snap(uint32_t hz, uint32_t step)
{
  uint32_t base = mr_band_min();

  if (step == 0)
    {
      return hz;
    }

  uint32_t off = (hz > base) ? hz - base : 0;
  uint32_t k = (off + step / 2) / step;

  return base + k * step;
}

void mr_tune_to(uint32_t hz, bool from_list)
{
  (void)from_list;

  if (hz < mr_band_min())
    {
      hz = mr_band_min();
    }
  else if (hz > mr_band_max())
    {
      hz = mr_band_max();
    }

  mr_mode_t mode = (mr_mode_t)mr_cfg.mode;

  if (mode != MR_MODE_AM && mode != MR_MODE_FM)
    {
      /* SSB는 BFO가 담당하므로 1 kHz 격자에 둔다 */
      hz = (hz + 500) / 1000 * 1000;
    }
  else
    {
      hz = snap(hz, mr_step_hz());
    }

  mr_cfg.freq = hz;

  if (mr_cfg.band >= 0 && mr_cfg.band < MR_BAND_COUNT)
    {
      mr_cfg.band_mem[mr_cfg.band] = hz;
    }

  s_tune_due = true;
  s_tune_at = 0;          /* 다음 서비스 주기에서 바로 */
}

void mr_tune_step(int32_t steps)
{
  uint32_t step = mr_step_hz();
  int64_t f = (int64_t)mr_cfg.freq + (int64_t)steps * (int64_t)step;

  if (f > (int64_t)mr_band_max())
    {
      f = mr_band_min();
    }
  else if (f < (int64_t)mr_band_min())
    {
      f = mr_band_max();
    }

  mr_tune_to((uint32_t)f, false);
}

void mr_band_select(int index)
{
  if (index < 0 || index >= MR_BAND_COUNT)
    {
      return;
    }

  mr_cfg.band = index;
  mr_cfg.mode = mr_band_table[index].mode;
  mr_cfg.freq = mr_cfg.band_mem[index];

  if (mr_cfg.freq < mr_band_table[index].min_hz ||
      mr_cfg.freq > mr_band_table[index].max_hz)
    {
      mr_cfg.freq = mr_band_table[index].min_hz;
    }

  s_tune_due = true;
  s_tune_at = 0;
}

void mr_focus_class(mr_class_t cls)
{
  /* 대역은 그대로 두고 모드만 클래스 기본값으로 */
  switch (cls)
    {
      case MR_CLASS_FM:
        mr_cycle_mode(0);
        break;

      default:
        break;
    }
}

/* ---- 순환 ---- */

void mr_cycle_band(int dir)
{
  int b = mr_cfg.band + (dir > 0 ? 1 : -1);

  if (b < 0) b = MR_BAND_COUNT - 1;
  if (b >= MR_BAND_COUNT) b = 0;
  mr_band_select(b);
}

void mr_cycle_mode(int dir)
{
  static const mr_mode_t seq[4] =
  {
    MR_MODE_FM, MR_MODE_AM, MR_MODE_LSB, MR_MODE_USB
  };

  int m = mr_cfg.mode;
  int i;

  for (i = 0; i < 4; i++)
    {
      if (seq[i] == (mr_mode_t)m)
        {
          break;
        }
    }

  m = (i + (dir > 0 ? 1 : 3)) & 3;
  mr_cfg.mode = seq[m];

  /* 모드에 맞는 대역으로 옮긴다 */
  if (seq[m] == MR_MODE_FM)
    {
      mr_band_select(0);
    }
  else if (seq[m] == MR_MODE_AM && mr_class_of((mr_mode_t)mr_cfg.mode) ==
             MR_CLASS_AM)
    {
      if (mr_cfg.band == 0 || mr_cfg.band >= 4)
        {
          mr_band_select(3);         /* SW */
        }
      else
        {
          s_tune_due = true;
          s_tune_at = 0;
        }
    }
  else
    {
      /* SSB: 지금 주파수가 햄 대역 안이면 그대로 */
      int b = mr_band_index_for_freq(mr_cfg.freq);

      if (b >= 4)
        {
          mr_band_select(b);
        }
      else
        {
          mr_band_select(seq[m] == MR_MODE_LSB ? 5 : 8);
        }
    }

  s_tune_due = true;
  s_tune_at = 0;
}

void mr_cycle_step(int dir)
{
  mr_class_t cls = mr_class_of((mr_mode_t)mr_cfg.mode);
  uint8_t n;
  uint8_t *idx = &mr_cfg.step_idx[cls];

  mr_steps(cls, &n);
  *idx = (uint8_t)((*idx + (dir > 0 ? 1 : n - 1)) % n);
}

void mr_cycle_bw(int dir)
{
  mr_class_t cls = mr_class_of((mr_mode_t)mr_cfg.mode);
  uint8_t *idx = &mr_cfg.bw_idx[cls];
  uint8_t n = (cls == MR_CLASS_FM) ? 5 : (cls == MR_CLASS_AM ? 7 : 6);

  *idx = (uint8_t)((*idx + (dir > 0 ? 1 : n - 1)) % n);

  if (s_open)
    {
      if (cls == MR_CLASS_FM)
        {
          ats_si_fm_bw(*idx);
        }
      else if (cls == MR_CLASS_AM)
        {
          ats_si_am_bw(*idx, false);
        }
      else
        {
          ats_si_ssb_bw(*idx);
        }
    }
}

void mr_cycle_volume(int dir)
{
  int v = mr_cfg.volume + (dir > 0 ? 2 : -2);

  if (v < 0) v = 0;
  if (v > 63) v = 63;
  mr_cfg.volume = (uint8_t)v;

  if (s_open)
    {
      ats_si_volume(mr_cfg.volume);
    }
}

void mr_cycle_brightness(int dir)
{
  int v = mr_cfg.brightness + (dir > 0 ? 5 : -5);

  if (v < 10) v = 10;
  if (v > 100) v = 100;
  mr_cfg.brightness = (uint8_t)v;
  ats_mini_backlight(mr_cfg.brightness);
}

void mr_cycle_agc(int dir)
{
  /* -1(AUTO) → 0 → 5 → 10 → 15 → 20 → 26 → -1 */
  static const int8_t seq[] = { -1, 0, 5, 10, 15, 20, 26 };
  int n = (int)sizeof(seq);
  int i;

  for (i = 0; i < n; i++)
    {
      if (seq[i] == mr_cfg.agc)
        {
          break;
        }
    }

  mr_cfg.agc = seq[(i + (dir > 0 ? 1 : n - 1)) % n];

  if (s_open)
    {
      if (mr_cfg.mode == MR_MODE_FM)
        {
          ats_si_agc(mr_cfg.agc);
        }
      else
        {
          ats_si_agc_am(mr_cfg.agc);
        }
    }
}

void mr_cycle_avc(int dir)
{
  int v = mr_cfg.avc + (dir > 0 ? 6 : -6);

  if (v < 12) v = 12;
  if (v > 90) v = 90;
  mr_cfg.avc = (uint8_t)v;

  if (s_open)
    {
      ats_si_am_avc(mr_cfg.avc);
    }
}

void mr_cycle_softmute(int dir)
{
  int v = mr_cfg.softmute + (dir > 0 ? 4 : -4);

  if (v < 0) v = 0;
  if (v > 63) v = 63;
  mr_cfg.softmute = (uint8_t)v;

  if (s_open)
    {
      ats_si_softmute(mr_cfg.softmute, mr_cfg.mode != MR_MODE_FM);
    }
}

void mr_toggle_mute(void)
{
  mr_cfg.mute = !mr_cfg.mute;

  if (s_open)
    {
      ats_si_hard_mute(mr_cfg.mute);
    }
}

void mr_toggle_rds(void)
{
  mr_cfg.rds = !mr_cfg.rds;

  if (s_open && mr_cfg.mode == MR_MODE_FM)
    {
      ats_si_rds_enable(mr_cfg.rds);
    }
}

void mr_toggle_mono(void)
{
  mr_cfg.mono = !mr_cfg.mono;

  if (s_open && mr_cfg.mode == MR_MODE_FM)
    {
      ats_si_mono(mr_cfg.mono);
    }
}

void mr_toggle_deemph(void)
{
  mr_cfg.deemph75 = !mr_cfg.deemph75;

  if (s_open && mr_cfg.mode == MR_MODE_FM)
    {
      ats_si_deemph(mr_cfg.deemph75);
    }
}

void mr_toggle_theme(void)
{
  mr_cfg.theme = !mr_cfg.theme;
}

void mr_toggle_hour24(void)
{
  mr_cfg.hour24 = !mr_cfg.hour24;
}

void mr_toggle_squelch(void)
{
  mr_cfg.squelch = !mr_cfg.squelch;
}

/* ---- 프리셋 ---- */

int mr_preset_first_empty(void)
{
  int i;

  for (i = 0; i < MR_PRESET_SLOTS; i++)
    {
      if (mr_cfg.preset[i].hz == 0)
        {
          return i;
        }
    }

  return -1;
}

void mr_preset_save_current(int slot)
{
  mr_preset_t *p;

  if (slot < 0 || slot >= MR_PRESET_SLOTS)
    {
      slot = mr_preset_first_empty();

      if (slot < 0)
        {
          slot = 0;
        }
    }

  p = &mr_cfg.preset[slot];
  p->hz = mr_cfg.freq;
  p->band = (uint8_t)mr_cfg.band;
  p->mode = (uint8_t)mr_cfg.mode;

  {
    uint32_t div = (mr_cfg.freq >= 30000000u) ? 1000000u : 1000u;
    uint32_t whole = mr_cfg.freq / div;
    uint32_t frac = (mr_cfg.freq % div) / (div / 100);
    char nm[32];

    snprintf(nm, sizeof(nm), "%.6s %.7lu.%02lu", mr_band_name(),
             (unsigned long)(whole % 10000000u),
             (unsigned long)(frac % 100u));
    memcpy(p->name, nm, sizeof(p->name));
    p->name[sizeof(p->name) - 1] = 0;
  }
}

void mr_preset_recall(int slot)
{
  mr_preset_t *p;

  if (slot < 0 || slot >= MR_PRESET_SLOTS)
    {
      return;
    }

  p = &mr_cfg.preset[slot];

  if (p->hz == 0)
    {
      return;
    }

  mr_cfg.band = p->band;
  mr_cfg.mode = p->mode;
  mr_cfg.freq = p->hz;
  mr_radio_retune();
}

/* ---- 하드웨어 ---- */

bool mr_radio_open(void)
{
  ats_si_rev_t rev;

  ats_mini_radio_power(false);
  ats_mini_amp_enable(false);
  usleep(2000);

  ats_mini_radio_power(true);
  usleep(10000);
  ats_mini_si_reset();

  if (ats_si_open() < 0)
    {
      return false;
    }

  if (ats_si_power_down() != 0)
    {
      /* 이미 꺼져 있으면 ERR가 날 수 있다: 무시 */
    }

  usleep(10000);

  if (ats_si_power_up(0, false) != 0)
    {
      return false;
    }

  usleep(50000);

  if (ats_si_rev(&rev) == 0)
    {
      printf("miniradio: SI%02X fw %d.%d\n", rev.pn, rev.fw_major,
             rev.fw_minor);
    }

  s_open = true;
  s_ssb_loaded = false;
  s_rds_dirty = false;
  memset(s_ps, 0, sizeof(s_ps));
  memset(s_rt, 0, sizeof(s_rt));
  memset(s_ps_ok, 0, sizeof(s_ps_ok));
  memset(s_rt_ok, 0, sizeof(s_rt_ok));

  ats_mini_amp_enable(true);
  ats_mini_audio_mute(false);

  mr_radio_apply_all();
  mr_radio_retune();
  return true;
}

/* ---- 칩 함수 전환 ---- */

bool mr_radio_is_open(void)
{
  return s_open;
}

static int s_func = -1;          /* -1 모름, 0 FM, 1 AM(+SSB 패치) */

static void apply_fm_props(void)
{
  uint8_t bw = mr_cfg.bw_idx[MR_CLASS_FM];

  ats_si_fm_bw(bw > 4 ? 0 : bw);
  ats_si_deemph(mr_cfg.deemph75);
  ats_si_mono(mr_cfg.mono);
  ats_si_softmute(mr_cfg.softmute, false);
  ats_si_agc(mr_cfg.agc);
  ats_si_rds_enable(mr_cfg.rds);
}

static void apply_am_props(void)
{
  uint8_t bw = mr_cfg.bw_idx[MR_CLASS_AM];

  if (mr_class_of((mr_mode_t)mr_cfg.mode) == MR_CLASS_SSB)
    {
      ats_si_ssb_bw(mr_cfg.bw_idx[MR_CLASS_SSB]);
      ats_si_bfo(mr_cfg.bfo);
    }
  else
    {
      ats_si_am_bw(bw, false);
    }

  ats_si_am_avc(mr_cfg.avc);
  ats_si_softmute(mr_cfg.softmute, true);
  ats_si_agc_am(mr_cfg.agc);
}

static bool ensure_fm(void)
{
  if (s_func == 0)
    {
      return true;
    }

  if (ats_si_power_up(0, false) != 0)
    {
      return false;
    }

  usleep(60000);
  s_func = 0;
  s_ssb_loaded = false;
  apply_fm_props();
  return true;
}

static bool ensure_am(bool ssb)
{
  if (ssb && !s_ssb_loaded)
    {
      if (ats_si_ssb_prepare(mr_cfg.bw_idx[MR_CLASS_SSB]) != 0)
        {
          return false;
        }

      s_func = 1;
      s_ssb_loaded = true;
      apply_am_props();
      return true;
    }

  if (s_func != 1)
    {
      if (ats_si_power_up(1, false) != 0)
        {
          return false;
        }

      usleep(60000);
      s_func = 1;
      s_ssb_loaded = false;
      apply_am_props();
      return true;
    }

  return true;
}

/* ---- 공개 API ---- */

void mr_radio_close(void)
{
  if (!s_open)
    {
      return;
    }

  ats_mini_amp_enable(false);
  ats_mini_audio_mute(true);
  ats_si_power_down();
  ats_si_close();
  ats_mini_radio_power(false);
  s_open = false;
  s_func = -1;
}

void mr_radio_volume_now(void)
{
  if (s_open)
    {
      ats_si_volume(mr_cfg.volume);
      ats_si_hard_mute(mr_cfg.mute);
    }
}

void mr_radio_apply_all(void)
{
  if (!s_open)
    {
      return;
    }

  ats_si_volume(mr_cfg.volume);
  ats_si_hard_mute(mr_cfg.mute);

  if (mr_cfg.mode == MR_MODE_FM)
    {
      apply_fm_props();
    }
  else
    {
      apply_am_props();
    }
}

void mr_radio_retune(void)
{
  s_tune_due = false;

  if (!s_open)
    {
      return;
    }

  if (mr_cfg.mode == MR_MODE_FM)
    {
      if (!ensure_fm())
        {
          return;
        }

      ats_si_fm_tune(mr_cfg.freq);
      ats_si_fm_bw(mr_cfg.bw_idx[MR_CLASS_FM]);
      return;
    }

  bool ssb = mr_class_of((mr_mode_t)mr_cfg.mode) == MR_CLASS_SSB;

  if (!ensure_am(ssb))
    {
      return;
    }

  uint8_t sb = (mr_cfg.mode == MR_MODE_LSB) ? ATS_SB_LSB :
               (mr_cfg.mode == MR_MODE_USB) ? ATS_SB_USB : ATS_SB_NONE;

  ats_si_am_tune(mr_cfg.freq, sb);

  if (ssb)
    {
      ats_si_bfo(mr_cfg.bfo);
    }
}

void mr_radio_service(uint32_t now_ms)
{
  if (s_tune_due && (int32_t)(now_ms - s_tune_at) >= 0)
    {
      mr_radio_retune();
    }
}

void mr_radio_seek(int dir)
{
  if (!s_open || mr_cfg.mode == MR_MODE_LSB || mr_cfg.mode == MR_MODE_USB)
    {
      return;
    }

  bool fm = (mr_cfg.mode == MR_MODE_FM);
  uint32_t spacing = fm ? 100000 : 9000;

  if (!fm && mr_cfg.band == 1)
    {
      spacing = 9000;               /* MW */
    }
  else if (!fm)
    {
      spacing = mr_band_table[mr_cfg.band].step_hz;
    }

  if (ats_si_seek(dir > 0, fm, mr_band_min(), mr_band_max(), spacing,
                  6, 0) != 0)
    {
      return;
    }

  /* STC 폴링: 최대 4초 */
  for (int i = 0; i < 80; i++)
    {
      uint32_t hz = 0;
      bool stc = false;

      usleep(50000);

      if (ats_si_tune_status(fm, &hz, &stc) != 0)
        {
          break;
        }

      if (stc)
        {
          if (hz >= mr_band_min() && hz <= mr_band_max())
            {
              mr_cfg.freq = hz;

              if (mr_cfg.band >= 0)
                {
                  mr_cfg.band_mem[mr_cfg.band] = hz;
                }
            }

          break;
        }
    }
}

void mr_radio_seek_cancel(void)
{
  s_tune_due = true;
  s_tune_at = 0;
}

bool mr_radio_rsq(mr_rsq_t *out)
{
  ats_si_rsq_t raw;

  memset(out, 0, sizeof(*out));

  if (!s_open)
    {
      return false;
    }

  if (mr_cfg.mode == MR_MODE_FM)
    {
      if (ats_si_fm_rsq(&raw) != 0)
        {
          return false;
        }
    }
  else
    {
      if (ats_si_am_rsq(&raw) != 0)
        {
          return false;
        }
    }

  out->rssi = raw.rssi;
  out->snr = raw.snr;
  out->multipath = raw.multipath;
  out->offset = raw.offset;
  out->stereo = raw.stereo;
  out->afc_ok = !raw.afc_rail;
  out->valid = raw.valid;
  out->soft_mute = raw.soft_mute;
  return true;
}

/* ---- RDS ---- */

bool mr_radio_rds(char *ps, char *rt)
{
  ats_si_rds_t g;
  bool changed = false;
  int i;

  if (!s_open || mr_cfg.mode != MR_MODE_FM || !mr_cfg.rds)
    {
      return false;
    }

  for (i = 0; i < 4; i++)
    {
      if (ats_si_rds_status(&g) != 0 || !g.synced)
        {
          break;
        }

      uint16_t type = (uint16_t)((g.block[1] >> 12) & 0x0F);

      if (type == 0)
        {
          int idx = g.block[1] & 0x03;

          if (idx < 4)
            {
              s_ps[idx * 2]     = (char)(g.block[3] >> 8);
              s_ps[idx * 2 + 1] = (char)(g.block[3] & 0xFF);
              s_ps_ok[idx] = 1;
              changed = true;
            }
        }
      else if (type == 2)
        {
          int idx = g.block[1] & 0x0F;

          if (idx < 16)
            {
              s_rt[idx * 4]     = (char)(g.block[2] >> 8);
              s_rt[idx * 4 + 1] = (char)(g.block[2] & 0xFF);
              s_rt[idx * 4 + 2] = (char)(g.block[3] >> 8);
              s_rt[idx * 4 + 3] = (char)(g.block[3] & 0xFF);
              s_rt_ok[idx] = 1;
              changed = true;
            }
        }
    }

  if (!changed)
    {
      return false;
    }

  for (i = 0; i < 8; i++)
    {
      if (!s_ps_ok[i])
        {
          s_ps[i * 2] = ' ';
          s_ps[i * 2 + 1] = ' ';
        }
    }

  s_ps[8] = 0;

  for (i = 0; i < 64; i++)
    {
      if (s_rt[i] == 0 || s_rt[i] == 0x0D)
        {
          s_rt[i] = ' ';
        }
    }

  s_rt[64] = 0;

  /* 앞뒤 공백 정리 */
  char *p = s_rt;

  while (*p == ' ')
    {
      p++;
    }

  memmove(s_rt, p, strlen(p) + 1);

  if (ps)
    {
      memcpy(ps, s_ps, 9);
    }

  if (rt)
    {
      memcpy(rt, s_rt, strlen(s_rt) + 1);
    }

  return true;
}

/* ---- 스캔 (ATS) ---- */

void mr_scan_begin(void)
{
  s_scan_hz = mr_band_min();
  s_scan_n = 0;
  s_scan_saved = 0;
}

bool mr_scan_step(void)
{
  if (!s_open)
    {
      return false;
    }

  uint32_t step = mr_step_hz();

  if (s_scan_hz < mr_band_min() || s_scan_hz > mr_band_max())
    {
      return false;
    }

  mr_cfg.freq = s_scan_hz;
  mr_radio_retune();

  s_scan_n++;

  mr_rsq_t q;

  if (mr_radio_rsq(&q))
    {
      int thr = (mr_cfg.mode == MR_MODE_FM) ? 18 : 12;

      if (q.rssi >= thr && q.snr >= 4)
        {
          int slot = mr_preset_first_empty();

          if (slot >= 0)
            {
              mr_preset_t *pc = &mr_cfg.preset[slot];

              pc->hz = s_scan_hz;
              pc->band = (uint8_t)mr_cfg.band;
              pc->mode = (uint8_t)mr_cfg.mode;
              {
                uint32_t div = (s_scan_hz >= 30000000u) ? 1000000u : 1000u;
                uint32_t whole = s_scan_hz / div;
                uint32_t frac = (s_scan_hz % div) / (div / 100);

                snprintf(pc->name, sizeof(pc->name), "%.8lu.%.2lu",
                         (unsigned long)(whole % 100000000u),
                         (unsigned long)(frac % 100u));
              }
              s_scan_saved++;
            }
        }
    }

  s_scan_hz += step;

  if (s_scan_hz > mr_band_max())
    {
      return false;
    }

  return true;
}

int mr_scan_found(void)
{
  return s_scan_saved;
}

int mr_scan_progress(void)
{
  uint32_t span = mr_band_max() - mr_band_min();
  uint32_t done = s_scan_hz - mr_band_min();

  if (span == 0)
    {
      return 100;
    }

  return (int)((uint64_t)done * 100 / span);
}
