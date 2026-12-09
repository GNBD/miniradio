/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * PSK31 (BPSK, 31.25 baud, Varicode) demodulator and reference modulator.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "dsp.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PSK31_ACQ_LEN 1024
#define PSK31_MAX_BITS 12

typedef struct {
    int      fs;
    int      sym_len;          /* samples per symbol at this rate */

    /* acquisition */
    bool     locked;
    int      acq_n;
    int16_t  acq[PSK31_ACQ_LEN];
    int      scan_count;

    /* carrier */
    float    f0;
    float    phase;
    float    df;               /* residual frequency, Hz */
    float    li, lq;           /* one-pole low-pass state */
    float    lpf_a;

    /* symbol */
    int      sym_pos;
    float    acc_i, acc_q;
    float    prev_i, prev_q;
    bool     have_prev;

    /* varicode */
    uint32_t shreg;

    int      level;
    int      bits;
} psk31_t;

void psk31_init(psk31_t *d, int fs);
void psk31_reset(psk31_t *d);

/* Feed samples.  Decoded characters are appended through put(). */
typedef void (*psk31_put_fn)(void *ctx, char c);
void psk31_feed(psk31_t *d, const int16_t *s, int n, psk31_put_fn put,
                void *ctx);

#ifdef DSP_ENABLE_ENCODE
/* Reference modulator used by the host tests and the loopback check.
   Returns the number of samples written, 0 when it does not fit. */
size_t psk31_encode(const char *text, int16_t *out, size_t cap, int fs,
                    float f0, float amp);
#endif

#ifdef __cplusplus
}
#endif
