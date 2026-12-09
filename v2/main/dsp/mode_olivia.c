/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * Olivia / Contestia family modem (Olivia only).
 *
 * Each block carries BitsPerSymbol characters.  A character is a 7-bit code:
 * the low six bits pick a row of the 64x64 Hadamard matrix, the top bit
 * negates it (bi-orthogonal code).  The chips are whitened with a 64-bit
 * scrambler, diagonally interleaved over the block's bit planes, and the
 * resulting symbol value is Gray coded onto the MFSK tones.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "mode_olivia.h"

#define OLIVIA_SCRAMBLE 0xE257E6D0291574ECull
#define OLIVIA_NSHIFT 13
#define OLIVIA_PI 3.14159265358979f

static uint8_t s_scr[64];

static void scramble_init(void)
{
    static bool done;
    if (done) {
        return;
    }
    for (int i = 0; i < 64; ++i) {
        s_scr[i] = (uint8_t)((OLIVIA_SCRAMBLE >> i) & 1u);
    }
    done = true;
}

bool olivia_cfg(olivia_cfg_t *c, int tones, int bw, int fs)
{
    if (!c) {
        return false;
    }
    if (tones != 8 && tones != 16) {
        return false;
    }
    c->tones = tones;
    c->bps = (tones == 8) ? 3 : 4;
    c->spacing = (float)bw / (float)tones;
    c->sym_len = (int)((float)fs / c->spacing + 0.5f);
    c->block_len = c->sym_len * OLIVIA_N;
    return true;
}

void olivia_init(olivia_t *d, const olivia_cfg_t *c, int fs,
                 int16_t *win, int win_cap)
{
    memset(d, 0, sizeof(*d));
    scramble_init();
    d->fs = fs;
    d->win = win;
    d->win_cap = win_cap;
    olivia_reset(d, c);
}

void olivia_reset(olivia_t *d, const olivia_cfg_t *c)
{
    d->cfg = *c;
    d->base = 1000.0f;
    d->offset = 0;
    d->sym_n = 0;
    d->fill = 0;
    d->locked = false;
}

/* Hadamard transform (Sylvester order, Jalocha butterfly).  Applying it
   twice scales by N, so it serves as both forward and inverse here. */
static void fht(float *a, int n)
{
    for (int step = 1; step < n; step <<= 1) {
        for (int p = 0; p < n; p += step << 1) {
            for (int q = p; q < p + step; ++q) {
                float b1 = a[q];
                float b2 = a[q + step];
                a[q] = b1 + b2;
                a[q + step] = b1 - b2;
            }
        }
    }
}

#ifdef DSP_ENABLE_ENCODE
static int gray(int v)
{
    return v ^ (v >> 1);
}
#endif

static int ungray(int v)
{
    int r = v;
    int shift = 1;
    while ((v >> shift) != 0) {
        r ^= v >> shift;
        shift++;
    }
    return r;
}

/* ---------------------------------------------------------------- decode */

static void decode_block(olivia_t *d, olivia_put_fn put, void *ctx)
{
    int bps = d->cfg.bps;
    uint8_t bits[OLIVIA_N][4];

    for (int t = 0; t < OLIVIA_N; ++t) {
        uint8_t v = (uint8_t)ungray(d->sym[t] & (d->cfg.tones - 1));
        for (int b = 0; b < bps; ++b) {
            bits[t][b] = (uint8_t)((v >> b) & 1u);
        }
    }

    for (int f = 0; f < bps; ++f) {
        float chip[OLIVIA_N];
        int codebit = (f * OLIVIA_NSHIFT) & (OLIVIA_N - 1);
        for (int t = 0; t < OLIVIA_N; ++t) {
            float v = bits[t][(f + t) % bps] ? -1.0f : 1.0f;
            if (s_scr[codebit]) {
                v = -v;
            }
            chip[t] = v;
            codebit = (codebit + 1) & (OLIVIA_N - 1);
        }
        fht(chip, OLIVIA_N);
        int best = 0;
        float bestv = 0.0f;
        for (int k = 0; k < OLIVIA_N; ++k) {
            float a = chip[k] < 0 ? -chip[k] : chip[k];
            if (a > bestv) {
                bestv = a;
                best = k;
            }
        }
        int code = (chip[best] >= 0.0f) ? best : best + OLIVIA_N;
        if (code >= 32 && code < 127) {
            put(ctx, (char)code);
        } else if (code == 10 || code == 13) {
            put(ctx, ' ');
        }
    }
}

static float sym_power(const int16_t *s, int i0, int n, float f, int fs)
{
    return dsp_tone_power(s + i0, n, f, fs);
}

/* Pick a base frequency by looking at one block worth of audio. */
static void acquire(olivia_t *d, const int16_t *s, int n)
{
    int fs = d->fs;
    int blk = d->cfg.block_len;
    if (n < blk) {
        return;
    }
    float mag = 0.0f;
    float peak = dsp_scan_peak(s, blk, fs, 200.0f, 2600.0f,
                               d->cfg.spacing / 2.0f, &mag);
    if (mag < 8.0f) {
        return;
    }
    float best_base = peak;
    float best_score = -1.0f;
    for (int k = 0; k < d->cfg.tones; ++k) {
        float base = peak - (float)k * d->cfg.spacing;
        if (base < 100.0f) {
            continue;
        }
        float score = 0.0f;
        for (int t = 0; t < 8; ++t) {
            int i0 = t * d->cfg.sym_len;
            float hi = 0.0f;
            for (int tone = 0; tone < d->cfg.tones; ++tone) {
                float p = sym_power(s, i0, d->cfg.sym_len,
                                    base + (float)tone * d->cfg.spacing, fs);
                if (p > hi) {
                    hi = p;
                }
            }
            score += hi;
        }
        if (score > best_score) {
            best_score = score;
            best_base = base;
        }
    }
    d->base = best_base;

    /* block alignment: the first sample of a 64-symbol block */
    int best_off = 0;
    float best_off_score = -1.0f;
    int step = d->cfg.sym_len / 4;
    if (step < 1) {
        step = 1;
    }
    for (int off = 0; off < d->cfg.sym_len && off + 16 * d->cfg.sym_len <= n;
         off += step) {
        float score = 0.0f;
        for (int t = 0; t < 16; ++t) {
            float hi = 0.0f;
            for (int tone = 0; tone < d->cfg.tones; ++tone) {
                float p = sym_power(s, off + t * d->cfg.sym_len,
                                    d->cfg.sym_len,
                                    d->base + (float)tone * d->cfg.spacing, fs);
                if (p > hi) {
                    hi = p;
                }
            }
            score += hi;
        }
        if (score > best_off_score) {
            best_off_score = score;
            best_off = off;
        }
    }
    d->offset = best_off;
    d->sym_n = 0;
    d->locked = true;
}

void olivia_feed(olivia_t *d, const int16_t *s, int n, olivia_put_fn put,
                 void *ctx)
{
    int blk = d->cfg.block_len;
    int need = blk + d->cfg.sym_len;
    int i = 0;
    while (i < n) {
        int room = need - d->fill;
        int take = (n - i) < room ? (n - i) : room;
        if (d->fill + take > d->win_cap) {
            take = d->win_cap - d->fill;
        }
        if (take <= 0) {
            break;
        }
        memcpy(d->win + d->fill, s + i, sizeof(int16_t) * (size_t)take);
        d->fill += take;
        i += take;

        if (d->fill < need) {
            break;
        }
        if (!d->locked) {
            acquire(d, d->win, d->fill);
            if (!d->locked) {
                memmove(d->win, d->win + d->cfg.sym_len,
                        sizeof(int16_t) * (size_t)(d->fill - d->cfg.sym_len));
                d->fill -= d->cfg.sym_len;
                continue;
            }
        }
        int start = d->offset;
        if (start < 0) {
            start = 0;
        }
        for (int t = 0; t < OLIVIA_N; ++t) {
            int idx = start + t * d->cfg.sym_len;
            float hi = -1.0f;
            int best = 0;
            for (int tone = 0; tone < d->cfg.tones; ++tone) {
                float p = sym_power(d->win, idx, d->cfg.sym_len,
                                    d->base + (float)tone * d->cfg.spacing,
                                    d->fs);
                if (p > hi) {
                    hi = p;
                    best = tone;
                }
            }
            d->sym[t] = (uint8_t)best;
        }
        decode_block(d, put, ctx);
        int slide = start + blk;
        if (slide > d->fill) {
            slide = d->fill;
        }
        memmove(d->win, d->win + slide,
                sizeof(int16_t) * (size_t)(d->fill - slide));
        d->fill -= slide;
        d->offset = 0;
    }
}

#ifdef DSP_ENABLE_ENCODE

static size_t olivia_block_audio(const uint8_t *syms, int tones, int fs,
                                 float base, float spacing, int sym_len,
                                 float amp, int16_t *out, float *phase)
{
    size_t o = 0;
    for (int t = 0; t < OLIVIA_N; ++t) {
        float f = base + (float)syms[t] * spacing;
        float dw = 2.0f * OLIVIA_PI * f / (float)fs;
        for (int i = 0; i < sym_len; ++i) {
            out[o++] = (int16_t)(amp * cosf(*phase));
            *phase += dw;
            if (*phase > 2.0f * OLIVIA_PI) {
                *phase -= 2.0f * OLIVIA_PI;
            }
        }
    }
    return o;
}

size_t olivia_encode(const char *text, int tones, int bw, int16_t *out,
                     size_t cap, int fs, float f0, float amp)
{
    olivia_cfg_t c;
    if (!olivia_cfg(&c, tones, bw, fs)) {
        return 0;
    }
    scramble_init();
    int bps = c.bps;
    int len = (int)strlen(text);
    int chars = len + bps * 2;         /* lead-in idle characters */
    int blocks = (chars + bps - 1) / bps;
    if ((size_t)blocks * (size_t)c.block_len > cap) {
        return 0;
    }
    float phase = 0.0f;
    size_t o = 0;
    int ci = -bps * 2;                 /* idle lead-in */
    for (int b = 0; b < blocks; ++b) {
        uint8_t sym[OLIVIA_N];
        memset(sym, 0, sizeof(sym));
        for (int f = 0; f < bps; ++f) {
            int ch = 0;
            int idx = ci + f;
            if (idx >= 0 && idx < len) {
                ch = (unsigned char)text[idx] & 0x7F;
            }
            float code[OLIVIA_N];
            memset(code, 0, sizeof(code));
            if (ch < OLIVIA_N) {
                code[ch] = 1.0f;
            } else {
                code[ch - OLIVIA_N] = -1.0f;
            }
            fht(code, OLIVIA_N);
            /* scramble + diagonal interleave */
            int codebit = (f * OLIVIA_NSHIFT) & (OLIVIA_N - 1);
            for (int t = 0; t < OLIVIA_N; ++t) {
                float v = code[t];
                if (s_scr[codebit]) {
                    v = -v;
                }
                codebit = (codebit + 1) & (OLIVIA_N - 1);
                if (v < 0.0f) {
                    sym[t] |= (uint8_t)(1u << ((f + t) % bps));
                }
            }
        }
        uint8_t tonesym[OLIVIA_N];
        for (int t = 0; t < OLIVIA_N; ++t) {
            tonesym[t] = (uint8_t)gray(sym[t]);
        }
        o += olivia_block_audio(tonesym, c.tones, fs, f0, c.spacing,
                                c.sym_len, amp, out + o, &phase);
        ci += bps;
    }
    return o;
}
#endif
