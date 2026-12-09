/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * CW and RTTY (Baudot, 45.45 baud, 170 Hz shift) text decoders.  Both work
 * on fixed slices of audio: 20 ms for CW, one bit (22 ms) for RTTY, which is
 * what the sampling task hands them.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "dsp.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*text_put_fn)(void *ctx, char c);

/* ------------------------------------------------------------------- CW */

typedef struct {
    int   fs;
    int   block;          /* samples per processing slice */
    float noise;
    bool  key;
    int   mark_ms;
    int   gap_ms;
    bool  letter_done;
    bool  word_done;
    char  code[10];
    int   len;
    int   level;
    float peak;
} cw_t;

void cw_init(cw_t *d, int fs);
void cw_reset(cw_t *d);
void cw_feed(cw_t *d, const int16_t *s, int n, text_put_fn put, void *ctx);

/* ----------------------------------------------------------------- RTTY */

typedef struct {
    int     fs;
    int     bit_samples;
    int     acc;          /* samples collected toward the next bit */
    int     state;
    int     bitcount;
    uint8_t data;
    bool    figs;
    int     level;
    int     mark_hz;
    int     shift_hz;
} rtty_t;

void rtty_init(rtty_t *d, int fs);
void rtty_reset(rtty_t *d);
void rtty_feed(rtty_t *d, const int16_t *s, int n, text_put_fn put, void *ctx);

#ifdef DSP_ENABLE_ENCODE
size_t cw_encode(const char *text, int16_t *out, size_t cap, int fs, float f0,
                 float amp, int wpm);
size_t rtty_encode(const char *text, int16_t *out, size_t cap, int fs,
                   float mark, float space, float amp);
#endif

#ifdef __cplusplus
}
#endif
