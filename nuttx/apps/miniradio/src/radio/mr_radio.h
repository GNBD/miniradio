/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 *
 * 라디오 모델: 대역·모드·스텝·프리셋·설정. 하드웨어는 drv/ats_si4732.c가 맡고,
 * 이 계층은 "무엇을 어떻게 튜닝할지"만 결정한다(시뮬레이터에서도 그대로 동작).
 *
 * 주파수 단위는 Hz. SI4732에는 FM → 10 kHz, AM/SSB → 1 kHz 단위로 넘긴다.
 */
#pragma once

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum
{
  MR_MODE_FM = 0,
  MR_MODE_AM,
  MR_MODE_LSB,
  MR_MODE_USB
} mr_mode_t;

typedef enum
{
  MR_CLASS_FM = 0,
  MR_CLASS_AM,
  MR_CLASS_SSB
} mr_class_t;

typedef struct
{
  const char *name;
  mr_mode_t   mode;
  uint32_t    min_hz;
  uint32_t    max_hz;
  uint32_t    step_hz;
  bool        ham;
} mr_band_t;

#define MR_BAND_COUNT 14
extern const mr_band_t mr_band_table[MR_BAND_COUNT];

/* 스텝 테이블 (miniradio와 같은 값) */
extern const uint32_t mr_fm_steps[];
extern const uint32_t mr_am_steps[];
extern const uint32_t mr_ssb_steps[];
extern const uint8_t  mr_fm_step_count;
extern const uint8_t  mr_am_step_count;
extern const uint8_t  mr_ssb_step_count;

#define MR_PRESET_SLOTS 32
#define MR_NAME_LEN     12

typedef struct
{
  uint32_t hz;
  uint8_t  band;
  uint8_t  mode;
  char     name[MR_NAME_LEN];
} mr_preset_t;

typedef struct
{
  int32_t  band;                        /* 현재 대역 인덱스 */
  int32_t  mode;                        /* mr_mode_t */
  uint32_t freq;                        /* Hz */
  uint32_t band_mem[MR_BAND_COUNT];     /* 대역별 마지막 주파수 */
  uint8_t  step_idx[3];                 /* FM/AM/SSB 클래스별 스텝 */
  uint8_t  bw_idx[3];
  int16_t  bfo;                         /* SSB BFO 오프셋 Hz */
  uint8_t  volume;                      /* 0..63 */
  uint8_t  mute;
  uint8_t  rds;
  uint8_t  mono;                        /* 1 = 스테레오 강제 해제 */
  uint8_t  deemph75;                    /* 1 = 75us (KR/US) */
  int8_t   agc;                         /* -1 = AUTO, 0..26 = 고정 이득 */
  uint8_t  avc;                         /* AM AVC 최대 이득 dB (12..90) */
  uint8_t  softmute;                    /* 0..63 dB */
  uint8_t  brightness;                  /* 10..100 % */
  uint8_t  theme;                       /* 0 = Light, 1 = Dark */
  uint8_t  hour24;                      /* 1 = 24시간제 */
  uint8_t  squelch;                     /* 1 = 스켈치 */
  uint8_t  unknown_sources;             /* 1 = 서드파티 .lua 애드온 허용 */
  uint8_t  root_enabled;                /* 1 = 로우레벨(GPIO/I²C/SI) API 허용 */
  int16_t  batt_cal;                    /* 배터리 전압 보정 mV */
  mr_preset_t preset[MR_PRESET_SLOTS];
} mr_settings_t;

extern mr_settings_t mr_cfg;

/* ---- 상태 질의 ---- */

mr_class_t mr_class_of(mr_mode_t mode);
const char *mr_mode_name(mr_mode_t mode);
const char *mr_mode_badge(mr_mode_t mode);   /* FM / AM / LSB / USB */
const uint32_t *mr_steps(mr_class_t cls, uint8_t *count);
uint32_t mr_step_hz(void);
uint32_t mr_band_min(void);
uint32_t mr_band_max(void);
const char *mr_band_name(void);

int  mr_band_index_for_freq(uint32_t hz);
void mr_band_select(int index);
void mr_tune_step(int32_t steps);
void mr_tune_to(uint32_t hz, bool from_list);
void mr_focus_class(mr_class_t cls);

/* ---- 설정 값 순환 (UI에서 호출) ---- */

void mr_cycle_band(int dir);
void mr_cycle_mode(int dir);
void mr_cycle_step(int dir);
void mr_cycle_bw(int dir);
void mr_cycle_volume(int dir);
void mr_cycle_brightness(int dir);
void mr_cycle_agc(int dir);
void mr_cycle_avc(int dir);
void mr_cycle_softmute(int dir);
void mr_toggle_mute(void);
void mr_toggle_rds(void);
void mr_toggle_mono(void);
void mr_toggle_deemph(void);
void mr_toggle_theme(void);
void mr_toggle_hour24(void);
void mr_toggle_squelch(void);

/* ---- 프리셋 ---- */

void mr_preset_save_current(int slot);
void mr_preset_recall(int slot);
int  mr_preset_first_empty(void);

/* ---- 하드웨어 ---- */

bool mr_radio_is_open(void);
bool mr_radio_open(void);
void mr_radio_close(void);
void mr_radio_apply_all(void);
void mr_radio_retune(void);
void mr_radio_volume_now(void);
void mr_radio_seek(int dir);
void mr_radio_seek_cancel(void);

typedef struct
{
  int      rssi;        /* dBuV */
  int      snr;         /* dB */
  int      multipath;   /* 0..100 */
  int      offset;      /* kHz */
  bool     stereo;
  bool     afc_ok;
  bool     valid;
  bool     soft_mute;
} mr_rsq_t;

bool mr_radio_rsq(mr_rsq_t *out);

/* RDS: PS(8자) + RadioText(최대 64자). 새 정보가 없으면 false. */
bool mr_radio_rds(char *ps, char *rt);

/* 스캔(ATS): 한 채널씩 넘기며 신호를 재고 멈춘다. */
void mr_scan_begin(void);
bool mr_scan_step(void);       /* true = 계속, false = 끝 */
int  mr_scan_found(void);
int  mr_scan_progress(void);   /* 0..100 */

/* 튜닝 요청을 실제 칩 전송으로 늦춰 보내는 서비스 루프(UI 메인에서 호출) */
void mr_radio_service(uint32_t now_ms);

/* 기본값 또는 저장된 값을 채운다 */
void mr_settings_defaults(void);

#ifdef __cplusplus
}
#endif
