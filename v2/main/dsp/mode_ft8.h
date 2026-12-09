/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * FT8 / FT4 receiver built on the ft8_lib DSP and LDPC decoder (MIT, see
 * licenses/ft8_lib.txt).  This file only turns audio into the waterfall the
 * library expects and packs its results into dsp_result_t.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "dsp.h"
#include "ft8lib/decode.h"

#ifdef __cplusplus
extern "C" {
#endif

#define FTX_PROTO_FT8 0
#define FTX_PROTO_FT4 1
#define FTX_PROTO_JS8 2

#define FTX_MIN_HZ 200.0f
#define FTX_MAX_HZ 2900.0f

typedef struct {
    int      proto;
    int      fs;
    int      block_size;
    int      subblock;
    int      nfft;
    float    symbol_period;
    int      min_bin;
    int      max_bin;
    int      num_bins;
    int      max_blocks;

    ftx_waterfall_t wf;
    void    *fft_cfg;
    void    *fft_mem;
    float   *window;
    float   *frame;
    float   *blk;
    int      fill;          /* samples buffered toward the next block */
} ftx_t;

/* How much PSRAM the instance needs (waterfall + FFT scratch). */
size_t ftx_need(int proto, int fs);
bool   ftx_init(ftx_t *d, void *mem, size_t cap, int proto, int fs);
void   ftx_reset(ftx_t *d);

/* Feed audio.  Exactly one slot worth is expected before ftx_decode(). */
void   ftx_feed(ftx_t *d, const int16_t *s, int n);

/* Decode the accumulated slot.  Returns the number of results written. */
int    ftx_decode(ftx_t *d, dsp_result_t *out, int max);

/* Slot geometry helpers (samples). */
int    ftx_slot_samples(int proto, int fs);

#ifdef DSP_ENABLE_ENCODE
/* Reference modulator: payload text -> int16 samples of one slot. */
size_t ftx_encode(int proto, const char *text, int16_t *out, size_t cap, int fs,
                  float f0, float amp);
#endif

#ifdef __cplusplus
}
#endif
