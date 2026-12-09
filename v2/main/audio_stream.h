/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * Internet audio (web radio) engine: HTTP(S) MP3 stream -> minimp3 -> I2S DAC.
 * The I2S pins, sample rate and stream URL are chosen by the caller (a Lua
 * add-on), so the firmware only provides the pipeline.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* I2S TX 초기화. mclk < 0 이면 MCLK 없음. rate 는 초기 샘플레이트(예 44100). */
esp_err_t audio_stream_setup(int bclk, int lrck, int din, int mclk, int rate);

/* URL(HTTP/HTTPS, ICECAST 포함) 재생 시작. 재생 태스크를 띄운다. */
esp_err_t audio_stream_play(const char *url);

void audio_stream_stop(void);
void audio_stream_release(void);         /* 정지 + I2S 해제 (애드온 종료 시) */
void audio_stream_set_volume(int pct);   /* 0..100 */
bool audio_stream_active(void);

#ifdef __cplusplus
}
#endif
