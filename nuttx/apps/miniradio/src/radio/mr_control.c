/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 *
 * 값 지정형 설정 API 구현. 칩 제어는 drv/ats_si4732.c 를 직접 부른다.
 */
#include <nuttx/config.h>

#include <stddef.h>

#include "mr_control.h"
#include "mr_radio.h"
#include "mr_store.h"
#include "ats_si4732.h"
#include <arch/board/ats_mini_board.h>

static int clamp_i(int v, int lo, int hi)
{
  if (v < lo) return lo;
  if (v > hi) return hi;
  return v;
}

uint8_t mr_step_count(void)
{
  uint8_t n = 0;

  mr_steps(mr_class_of((mr_mode_t)mr_cfg.mode), &n);
  return n;
}

uint8_t mr_bw_count(void)
{
  switch (mr_class_of((mr_mode_t)mr_cfg.mode))
    {
      case MR_CLASS_FM:  return 5;
      case MR_CLASS_AM:  return 7;
      default:           return 6;
    }
}

void mr_set_volume(int v)
{
  mr_cfg.volume = (uint8_t)clamp_i(v, 0, 63);

  if (mr_radio_is_open())
    {
      ats_si_volume(mr_cfg.volume);
    }
}

void mr_set_band(int idx)
{
  if (idx < 0 || idx >= MR_BAND_COUNT)
    {
      return;
    }

  mr_band_select(idx);
  mr_radio_retune();
}

void mr_set_mode(int mode)
{
  mr_class_t cls;

  if (mode < MR_MODE_FM || mode > MR_MODE_USB)
    {
      return;
    }

  cls = mr_class_of((mr_mode_t)mode);
  mr_cfg.mode = mode;

  if (cls == MR_CLASS_FM && mr_cfg.band != 0)
    {
      mr_band_select(0);
    }
  else if (cls == MR_CLASS_AM && (mr_cfg.band == 0 || mr_cfg.band >= 4))
    {
      mr_band_select(3);              /* SW */
    }
  else if (cls == MR_CLASS_SSB && mr_cfg.band < 4)
    {
      mr_band_select(mode == MR_MODE_LSB ? 5 : 8);
    }

  mr_cfg.mode = mode;                 /* band_select가 모드를 덮어쓴다 */

  if (mr_cfg.freq < mr_band_min())
    {
      mr_cfg.freq = mr_band_min();
    }
  else if (mr_cfg.freq > mr_band_max())
    {
      mr_cfg.freq = mr_band_max();
    }

  mr_radio_retune();
}

void mr_set_step_index(int idx)
{
  mr_class_t cls = mr_class_of((mr_mode_t)mr_cfg.mode);
  uint8_t n = mr_step_count();

  if (n == 0)
    {
      return;
    }

  idx = clamp_i(idx, 0, n - 1);
  mr_cfg.step_idx[cls] = (uint8_t)idx;
}

void mr_set_bw_index(int idx)
{
  mr_class_t cls = mr_class_of((mr_mode_t)mr_cfg.mode);
  uint8_t n = mr_bw_count();

  idx = clamp_i(idx, 0, n - 1);
  mr_cfg.bw_idx[cls] = (uint8_t)idx;

  if (!mr_radio_is_open())
    {
      return;
    }

  if (cls == MR_CLASS_FM)
    {
      ats_si_fm_bw((uint8_t)idx);
    }
  else if (cls == MR_CLASS_AM)
    {
      ats_si_am_bw((uint8_t)idx, false);
    }
  else
    {
      ats_si_ssb_bw((uint8_t)idx);
    }
}

void mr_set_bfo(int hz)
{
  mr_cfg.bfo = (int16_t)clamp_i(hz, -5000, 5000);

  if (mr_class_of((mr_mode_t)mr_cfg.mode) == MR_CLASS_SSB &&
      mr_radio_is_open())
    {
      ats_si_bfo(mr_cfg.bfo);
    }
}

void mr_set_agc(int idx)
{
  mr_cfg.agc = (int8_t)clamp_i(idx, -1, 26);

  if (!mr_radio_is_open())
    {
      return;
    }

  if (mr_cfg.mode == MR_MODE_FM)
    {
      ats_si_agc(mr_cfg.agc);
    }
  else
    {
      ats_si_agc_am(mr_cfg.agc);
    }
}

void mr_set_avc(int db)
{
  mr_cfg.avc = (uint8_t)clamp_i(db, 12, 90);

  if (mr_radio_is_open())
    {
      ats_si_am_avc(mr_cfg.avc);
    }
}

void mr_set_softmute(int db)
{
  mr_cfg.softmute = (uint8_t)clamp_i(db, 0, 63);

  if (mr_radio_is_open())
    {
      ats_si_softmute(mr_cfg.softmute, mr_cfg.mode != MR_MODE_FM);
    }
}

void mr_set_mute(bool on)
{
  mr_cfg.mute = on ? 1 : 0;

  if (mr_radio_is_open())
    {
      ats_si_hard_mute(on);
    }
}

void mr_set_deemph(bool us75)
{
  mr_cfg.deemph75 = us75 ? 1 : 0;

  if (mr_radio_is_open() && mr_cfg.mode == MR_MODE_FM)
    {
      ats_si_deemph(us75);
    }
}

void mr_set_stereo(bool stereo)
{
  mr_cfg.mono = stereo ? 0 : 1;

  if (mr_radio_is_open() && mr_cfg.mode == MR_MODE_FM)
    {
      ats_si_mono(mr_cfg.mono);
    }
}

void mr_set_rds(bool on)
{
  mr_cfg.rds = on ? 1 : 0;

  if (mr_radio_is_open() && mr_cfg.mode == MR_MODE_FM)
    {
      ats_si_rds_enable(on);
    }
}

void mr_set_squelch(bool on)
{
  mr_cfg.squelch = on ? 1 : 0;
}

void mr_set_brightness(int pct)
{
  mr_cfg.brightness = (uint8_t)clamp_i(pct, 10, 100);
  ats_mini_backlight(mr_cfg.brightness);
}

void mr_set_theme(int dark)
{
  mr_cfg.theme = dark ? 1 : 0;
}
