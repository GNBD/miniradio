/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 *
 * SI4732-A10 저수준 드라이버 (NuttX I²C 캐릭터 드라이버 위).
 * 명령/응답 프레임은 Silicon Labs AN332를 따르며 miniradio의
 * components/si4732와 같은 인코딩을 쓴다(현장 검증된 순서 그대로).
 *
 * 주파수 단위는 호출자가 Hz로 넘기고, 칩에는 FM 10 kHz / AM 1 kHz 단위로 준다.
 */
#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ATS_SI_ADDR        0x11
#define ATS_SI_OK          0

/* SSB 사이드밴드 값 (AM_TUNE_FREQ ARG1 bit7:6) */
#define ATS_SB_NONE        0
#define ATS_SB_LSB         1
#define ATS_SB_USB         2

typedef struct
{
  int     rssi;         /* dBuV */
  int     snr;          /* dB */
  int     multipath;    /* 0..100 (FM) */
  int     offset;       /* kHz */
  bool    valid;
  bool    stereo;
  bool    afc_rail;
  bool    soft_mute;
} ats_si_rsq_t;

typedef struct
{
  int     pn;
  int     fw_major;
  int     fw_minor;
  int     chip_rev;
} ats_si_rev_t;

int  ats_si_open(void);
void ats_si_close(void);
int  ats_si_power_up(int func, bool patch);   /* func: 0=FM, 1=AM */
int  ats_si_power_down(void);
int  ats_si_rev(ats_si_rev_t *out);
int  ats_si_ssb_prepare(uint8_t ssb_bw);

int  ats_si_fm_tune(uint32_t hz);
int  ats_si_am_tune(uint32_t hz, uint8_t sideband);

int  ats_si_fm_rsq(ats_si_rsq_t *out);
int  ats_si_am_rsq(ats_si_rsq_t *out);

int  ats_si_set_prop(uint16_t prop, uint16_t value);
int  ats_si_get_prop(uint16_t prop, uint16_t *value);
int  ats_si_volume(uint8_t vol);
int  ats_si_hard_mute(bool mute);
int  ats_si_fm_bw(uint8_t code);
int  ats_si_am_bw(uint8_t code, bool line_filter);
int  ats_si_ssb_bw(uint8_t code);          /* SSB_MODE.AUDIOBW */
int  ats_si_deemph(bool us75);
int  ats_si_softmute(uint8_t atten_db, bool am);
int  ats_si_am_avc(uint8_t gain_db);
int  ats_si_agc(int8_t index);             /* FM, -1 = AUTO */
int  ats_si_agc_am(int8_t index);          /* AM/SSB, -1 = AUTO */
int  ats_si_mono(bool force_mono);
int  ats_si_bfo(int16_t hz);
int  ats_si_rds_enable(bool on);

int  ats_si_seek(bool up, bool fm, uint32_t bottom_hz, uint32_t top_hz,
                 uint32_t spacing_hz, uint8_t rssi_thr, uint8_t snr_thr);
int  ats_si_tune_status(bool fm, uint32_t *freq_hz, bool *stc);
int  ats_si_int_status(uint8_t *raw);

typedef struct
{
  bool     synced;
  uint16_t block[4];
  uint8_t  errors;
} ats_si_rds_t;

int  ats_si_rds_status(ats_si_rds_t *out);

/* SSB 패치 데이터 (PU2CLR MIT) */
extern const uint8_t ats_ssb_patch[];
extern const size_t  ats_ssb_patch_size;

#ifdef __cplusplus
}
#endif
