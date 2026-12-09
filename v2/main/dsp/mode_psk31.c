/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * PSK31 receiver.
 *
 * The audio is mixed down with a numerically controlled oscillator, low-pass
 * filtered to the 31 Hz PSK31 bandwidth, integrated over one 31.25 baud symbol
 * and differentially detected (BPSK31 sends a phase reversal for a 0 bit).
 * A decision-directed Costas loop at symbol rate tracks the residual carrier
 * phase; the symbol clock is fixed after a one-time timing search because the
 * two ends of a PSK31 contact share the same nominal rate.
 */
#include <math.h>
#include <string.h>

#include "mode_psk31.h"

#define PSK31_LO   250.0f
#define PSK31_HI   2400.0f
#define PSK31_STEP 15.625f

void psk31_init(psk31_t *d, int fs)
{
    memset(d, 0, sizeof(*d));
    d->fs = fs;
    d->sym_len = (int)((float)fs / 31.25f + 0.5f);
    /* 60 Hz one-pole low pass: enough for 31.25 baud, rejects the neighbour
       signal 100 Hz away in the usual PSK31 watering hole. */
    d->lpf_a = 1.0f - expf(-2.0f * DSP_PI * 60.0f / (float)fs);
    psk31_reset(d);
}

void psk31_reset(psk31_t *d)
{
    d->locked = false;
    d->acq_n = 0;
    d->scan_count = 0;
    d->f0 = 1000.0f;
    d->phase = 0.0f;
    d->df = 0.0f;
    d->li = d->lq = 0.0f;
    d->sym_pos = 0;
    d->acc_i = d->acc_q = 0.0f;
    d->prev_i = d->prev_q = 0.0f;
    d->have_prev = false;
    d->shreg = 0;
    d->level = 0;
    d->bits = 0;
}

/* Rectangular-window tone power, used on the squared audio. */
static float dsp_tone_power_dummy(const float *s, int n, float freq, int fs)
{
    double w = 2.0 * M_PI * freq / (double)fs;
    double c = 2.0 * cos(w);
    double s0 = 0.0, s1 = 0.0, s2 = 0.0;
    for (int i = 0; i < n; ++i) {
        s0 = (double)s[i] + c * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    double p = s1 * s1 + s2 * s2 - c * s1 * s2;
    if (p < 0.0) { p = 0.0; }
    return (float)(2.0 * sqrt(p) / n);
}

/* BPSK31 suppresses the carrier, so the spectrum has two lobes 31.25 Hz
   apart and nothing at the centre.  Squaring the audio folds the data away and
   puts a line at twice the carrier, which is what the scan below looks for. */
static float psk31_sq_scan(psk31_t *d, int n, float *mag)
{
    static float sq[PSK31_ACQ_LEN + 1];
    double mean = 0.0;
    for (int i = 0; i < n; ++i) {
        mean += d->acq[i];
    }
    mean /= (double)n;
    const float scale = 1.0f / 2048.0f;
    for (int i = 0; i < n; ++i) {
        float v = ((float)d->acq[i] - (float)mean) * scale;
        sq[i] = v * v;
    }
    float best = 0.0f;
    float best_f = 0.0f;
    /* 7.8125 Hz = one bin of the 1024 sample window at 8 kHz */
    const float step = (float)d->fs / (float)n;
    for (float f = 600.0f; f <= 5000.0f; f += step) {
        float m = dsp_tone_power_dummy(sq, n, f, d->fs);
        if (m > best) {
            best = m;
            best_f = f;
        }
    }
    *mag = best;
    return best_f;
}

/* Timing: the acquisition buffer starts at an arbitrary point inside a
   symbol, so try every phase and keep the one whose symbols integrate
   strongest. */
static int psk31_timing(psk31_t *d, float f0)
{
    const int n = PSK31_ACQ_LEN;
    const int spb = d->sym_len;
    int best_off = 0;
    float best = -1.0f;
    for (int off = 0; off < spb; off += 4) {
        float total = 0.0f;
        for (int b = 0; b < 4 && off + (b + 1) * spb <= n; ++b) {
            float vi, vq;
            dsp_tone_iq(d->acq + off + b * spb, spb, f0, d->fs, &vi, &vq);
            total += sqrtf(vi * vi + vq * vq);
        }
        if (total > best) {
            best = total;
            best_off = off;
        }
    }
    return best_off;
}

static bool psk31_acquire(psk31_t *d)
{
    float mag = 0.0f;
    float f2 = psk31_sq_scan(d, PSK31_ACQ_LEN, &mag);
    if (mag < 0.02f) {
        return false;
    }
    float f = f2 * 0.5f;
    if (f < PSK31_LO || f > PSK31_HI) {
        return false;
    }
    /* Refine with the phase difference between the two halves of the window. */
    int half = PSK31_ACQ_LEN / 2;
    float i1, q1, i2, q2;
    dsp_tone_iq(d->acq, half, f, d->fs, &i1, &q1);
    dsp_tone_iq(d->acq + half, half, f, d->fs, &i2, &q2);
    float cross = i2 * q1 - q2 * i1;
    float dot = i2 * i1 + q2 * q1;
    float dphi = atan2f(cross, dot);
    float dt = (float)half / (float)d->fs;
    float corr = dphi / (2.0f * DSP_PI * dt);
    if (corr < 300.0f && corr > -300.0f) {
        f += corr * 0.5f;
    }
    if (f < 100.0f || f > 3500.0f) {
        return false;
    }

    int off = psk31_timing(d, f);

    d->f0 = f;
    d->df = 0.0f;
    d->phase = 0.0f;
    d->li = d->lq = 0.0f;
    d->locked = true;
    /* The buffer ends exactly one symbol period after the next boundary. */
    d->sym_pos = d->sym_len - off;
    if (d->sym_pos >= d->sym_len) {
        d->sym_pos = 0;
    }
    d->acc_i = d->acc_q = 0.0f;
    d->have_prev = false;
    d->shreg = 0;
    d->bits = 0;
    return true;
}

static void psk31_bit(psk31_t *d, int bit, psk31_put_fn put, void *ctx)
{
    d->shreg = (d->shreg << 1) | (uint32_t)(bit & 1);
    d->bits++;
    if ((d->shreg & 3u) != 0u) {
        return;
    }
    uint32_t code = d->shreg >> 2;
    if (code) {
        char c = dsp_varicode_decode(code);
        if (c) {
            put(ctx, c);
        }
    }
    d->shreg = 0;
}

void psk31_feed(psk31_t *d, const int16_t *s, int n, psk31_put_fn put,
                void *ctx)
{
    float w = 2.0f * DSP_PI / (float)d->fs;

    for (int k = 0; k < n; ++k) {
        if (!d->locked) {
            d->acq[d->acq_n++] = s[k];
            if (d->acq_n < PSK31_ACQ_LEN) {
                continue;
            }
            d->acq_n = 0;
            if (!psk31_acquire(d)) {
                continue;
            }
            /* restart the symbol window at the acquisition point */
            d->sym_pos = 0;
            d->acc_i = d->acc_q = 0.0f;
            d->phase = 0.0f;
            continue;
        }

        /* Mix down.  The NCO runs at the estimated carrier; the Costas loop
           nudges it once per symbol. */
        float ph = d->phase;
        float c = cosf(ph);
        float sn = -sinf(ph);
        float x = (float)s[k];
        float mi = x * c;
        float mq = x * sn;
        d->li += d->lpf_a * (mi - d->li);
        d->lq += d->lpf_a * (mq - d->lq);
        d->phase += w * (d->f0 + d->df);
        if (d->phase > 2.0f * DSP_PI) {
            d->phase -= 2.0f * DSP_PI;
        }

        d->acc_i += d->li;
        d->acc_q += d->lq;
        if (++d->sym_pos < d->sym_len) {
            continue;
        }
        d->sym_pos = 0;

        float ai = d->acc_i;
        float aq = d->acc_q;
        d->acc_i = d->acc_q = 0.0f;

        float mag = sqrtf(ai * ai + aq * aq) / (float)d->sym_len;
        int lvl = (int)(mag * 0.25f);
        if (lvl > 100) { lvl = 100; }
        d->level = lvl;

        if (!d->have_prev) {
            d->prev_i = ai;
            d->prev_q = aq;
            d->have_prev = true;
            continue;
        }

        /* Differential detection: no phase change means a 1 bit. */
        float dot = ai * d->prev_i + aq * d->prev_q;
        int bit = (dot >= 0.0f) ? 1 : 0;
        d->prev_i = ai;
        d->prev_q = aq;
        psk31_bit(d, bit, put, ctx);

        /* Costas: the imaginary part of the symbol after derotating by the
           decision phase is the phase error. */
        float err = (ai >= 0.0f) ? aq : -aq;
        float norm = sqrtf(ai * ai + aq * aq) + 1e-3f;
        err /= norm;
        d->df += 0.05f * err;
        if (d->df > 30.0f) { d->df = 30.0f; }
        if (d->df < -30.0f) { d->df = -30.0f; }
        d->phase += 0.15f * err;
    }
}

#ifdef DSP_ENABLE_ENCODE

/* Build the differentially encoded bit stream. */
static int psk31_bits(const char *text, uint8_t *bits, int cap)
{
    int n = 0;
    for (int i = 0; i < 32 && n < cap; ++i) {
        bits[n++] = 0;                       /* idle preamble */
    }
    for (const char *p = text; *p; ++p) {
        const char *v = dsp_varicode_of(*p);
        if (!v) {
            continue;
        }
        for (const char *q = v; *q && n < cap; ++q) {
            bits[n++] = (uint8_t)(*q - '0');
        }
        for (int i = 0; i < 2 && n < cap; ++i) {
            bits[n++] = 0;                   /* character separator */
        }
    }
    for (int i = 0; i < 32 && n < cap; ++i) {
        bits[n++] = 0;
    }
    return n;
}

size_t psk31_encode(const char *text, int16_t *out, size_t cap, int fs,
                    float f0, float amp)
{
    static uint8_t bits[4096];
    int nb = psk31_bits(text, bits, (int)sizeof(bits));
    int spb = (int)((float)fs / 31.25f + 0.5f);
    size_t need = (size_t)nb * (size_t)spb;
    if (need > cap) {
        return 0;
    }
    float phase = 0.0f;
    float w = 2.0f * DSP_PI * f0 / (float)fs;
    size_t o = 0;
    for (int b = 0; b < nb; ++b) {
        if (!bits[b]) {
            phase += DSP_PI;                 /* 180 degree reversal for 0 */
            if (phase > 2.0f * DSP_PI) {
                phase -= 2.0f * DSP_PI;
            }
        }
        for (int i = 0; i < spb; ++i) {
            out[o++] = (int16_t)(amp * cosf(phase));
            phase += w;
            if (phase > 2.0f * DSP_PI) {
                phase -= 2.0f * DSP_PI;
            }
        }
    }
    return o;
}
#endif
