/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * WSPR (K1JT) receiver: 4-FSK, 162 symbols, 1.4648 baud, K=32 rate 1/2
 * convolutional code, 50-bit type 1 message.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "dsp.h"

#ifdef __cplusplus
extern "C" {
#endif

#define WSPR_SYMBOLS 162
#define WSPR_BITS    162
#define WSPR_FS_MIN  8000

typedef struct {
    int   fs;
    float symbol_len;       /* samples per symbol (fractional) */
    int   nsamples;         /* total transmission length */
} wspr_geo_t;

typedef struct {
    wspr_geo_t geo;
    int16_t   *audio;       /* owned by the caller (PSRAM ring) */
} wspr_t;

void wspr_geo(wspr_geo_t *g, int fs);

/* Decode one full window (geo.nsamples plus a little slack).
   audio must hold at least geo.nsamples samples. */
int wspr_decode(const wspr_geo_t *g, const int16_t *audio, dsp_result_t *out);

#ifdef DSP_ENABLE_ENCODE
size_t wspr_encode(const char *call, const char *grid, int dbm, int16_t *out,
                   size_t cap, int fs, float f0, float amp);
#endif

#ifdef __cplusplus
}
#endif
