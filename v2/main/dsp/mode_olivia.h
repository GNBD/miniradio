/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * Olivia MFSK (8/250 and 16/500): Walsh-Hadamard block code, 64-bit
 * scrambler, diagonal bit-plane interleaver, Gray-coded tones.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "dsp.h"

#ifdef __cplusplus
extern "C" {
#endif

#define OLIVIA_N 64          /* symbols (and chips) per block */

typedef struct {
    int tones;               /* 8 or 16 */
    int bps;                 /* bits per symbol = log2(tones) */
    float spacing;           /* Hz between tones = baud */
    int sym_len;             /* samples per symbol */
    int block_len;           /* samples per block */
} olivia_cfg_t;

#define OLIVIA_WIN_BLOCKS 2

typedef struct {
    olivia_cfg_t cfg;
    int    fs;
    float  base;             /* lowest tone frequency */
    int    offset;           /* first sample of a block inside win */
    uint8_t sym[OLIVIA_N];
    int    sym_n;
    bool   locked;
    int16_t *win;            /* scratch buffer supplied by the caller */
    int    win_cap;
    int    fill;
} olivia_t;

bool olivia_cfg(olivia_cfg_t *c, int tones, int bw, int fs);
void olivia_init(olivia_t *d, const olivia_cfg_t *c, int fs,
                 int16_t *win, int win_cap);
void olivia_reset(olivia_t *d, const olivia_cfg_t *c);

typedef void (*olivia_put_fn)(void *ctx, char c);
void olivia_feed(olivia_t *d, const int16_t *s, int n, olivia_put_fn put,
                 void *ctx);

#ifdef DSP_ENABLE_ENCODE
size_t olivia_encode(const char *text, int tones, int bw, int16_t *out,
                     size_t cap, int fs, float f0, float amp);
#endif

#ifdef __cplusplus
}
#endif
