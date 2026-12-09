/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * WSPR receive chain.
 *
 *   audio -> tone powers over 162 symbol slots -> de-interleave -> K=32 r=1/2
 *   sequence decode (stack/M-algorithm) -> 50-bit type 1 unpack
 *
 * WSPR symbols carry one sync bit (LSB of the tone) and one coded bit (MSB),
 * so the tone index is sync + 2*data and the four tone powers give a soft
 * value for the data bit directly.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "mode_wspr.h"

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif

#define WSPR_TONE_STEP (12000.0f / 8192.0f)
#define WSPR_POLY0 0xF2D05351u
#define WSPR_POLY1 0xE4613C47u
#define WSPR_K 32
#define WSPR_INFO 81          /* 50 message bits + 31 zero tail */
#define WSPR_PATHS 64

static const uint8_t s_sync_packed[21] = {
    0xc0, 0x8e, 0x25, 0xe0, 0x25, 0x02, 0xcd, 0x1a, 0x1a, 0xa9, 0x2c,
    0x6a, 0x20, 0x93, 0xb3, 0x47, 0x05, 0x30, 0x1a, 0xc6, 0x00,
};

static int wspr_sync_bit(int i)
{
    return (s_sync_packed[i >> 3] >> (7 - (i & 7))) & 1;
}

static uint8_t bitrev8(uint8_t v)
{
    v = (uint8_t)((v & 0xF0) >> 4 | (v & 0x0F) << 4);
    v = (uint8_t)((v & 0xCC) >> 2 | (v & 0x33) << 2);
    v = (uint8_t)((v & 0xAA) >> 1 | (v & 0x55) << 1);
    return v;
}

static uint32_t parity32(uint32_t v)
{
    v ^= v >> 16;
    v ^= v >> 8;
    v ^= v >> 4;
    return (0x6996u >> (v & 0x0Fu)) & 1u;
}

void wspr_geo(wspr_geo_t *g, int fs)
{
    g->fs = fs;
    g->symbol_len = (float)fs * 8192.0f / 12000.0f;
    g->nsamples = (int)(g->symbol_len * WSPR_SYMBOLS + 0.5f);
}

/* ------------------------------------------------------------- unpacking */

static const char s_a37[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ ";
static const char s_a36[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
static const char s_a27[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ ";

#ifdef DSP_ENABLE_ENCODE
static int idx_of(const char *set, char c)
{
    const char *p = strchr(set, c);
    return p ? (int)(p - set) : -1;
}
#endif

static bool wspr_unpack(uint64_t msg50, dsp_result_t *r)
{
    uint32_t call = (uint32_t)((msg50 >> 22) & 0x0FFFFFFFu);
    uint32_t gp = (uint32_t)(msg50 & 0x3FFFFFu);

    char f[7];
    f[5] = s_a27[call % 27]; call /= 27;
    f[4] = s_a27[call % 27]; call /= 27;
    f[3] = s_a27[call % 27]; call /= 27;
    f[2] = s_a36[call % 10]; call /= 10;
    f[1] = s_a36[call % 36]; call /= 36;
    f[0] = s_a37[call % 37];
    f[6] = '\0';
    int start = (f[0] == ' ') ? 1 : 0;
    snprintf(r->call, sizeof(r->call), "%s", f + start);

    int power = (int)(gp % 128) - 64;
    uint32_t grid = gp / 128;
    int lonf = (int)((179 - (int)(grid / 180)) / 10);
    int lons = (int)((179 - (int)(grid / 180)) % 10);
    int latf = (int)((grid % 180) / 10);
    int lats = (int)((grid % 180) % 10);
    if (lonf < 0 || lonf > 17 || latf < 0 || latf > 17 || lons > 9 || lats > 9) {
        return false;
    }
    snprintf(r->grid, sizeof(r->grid), "%c%c%d%d", 'A' + lonf, 'A' + latf,
             lons, lats);
    snprintf(r->msg, sizeof(r->msg), "%s %s %d", r->call, r->grid, power);
    snprintf(r->info, sizeof(r->info), "%d dBm", power);
    return true;
}

/* --------------------------------------------------------------- decode */

typedef struct {
    uint32_t reg;
    float    score;
    uint8_t  bits[WSPR_INFO];
} path_t;

static void conv_out(uint32_t reg, int *b0, int *b1)
{
    *b0 = (int)parity32(reg & WSPR_POLY0);
    *b1 = (int)parity32(reg & WSPR_POLY1);
}

/* M-algorithm over the 81 information bits.  The last 31 bits are the zero
   tail, which prunes the tree hard and fixes the end state. */
static bool wspr_fec(const float *soft, uint8_t *info)
{
#ifdef ESP_PLATFORM
    static path_t *arena;
    if (!arena) {
        arena = (path_t *)heap_caps_malloc(
            sizeof(path_t) * (size_t)(WSPR_PATHS * 3), MALLOC_CAP_SPIRAM);
        if (!arena) {
            return false;
        }
    }
    path_t *cur = arena;
    path_t *nxt = arena + WSPR_PATHS;
#else
    static path_t cur[WSPR_PATHS];
    static path_t nxt[WSPR_PATHS * 2];
#endif
    int ncur = 1;
    cur[0].reg = 0;
    cur[0].score = 0.0f;
    memset(cur[0].bits, 0, sizeof(cur[0].bits));

    for (int step = 0; step < WSPR_INFO; ++step) {
        int nn = 0;
        int maxb = (step < 50) ? 2 : 1;      /* tail bits are zero */
        for (int p = 0; p < ncur; ++p) {
            for (int b = 0; b < maxb; ++b) {
                path_t *q = &nxt[nn];
                uint32_t reg = (cur[p].reg << 1) | (uint32_t)b;
                int o0, o1;
                conv_out(reg, &o0, &o1);
                float s0 = soft[2 * step];
                float s1 = soft[2 * step + 1];
                q->score = cur[p].score + (o0 ? s0 : -s0) + (o1 ? s1 : -s1);
                q->reg = reg;
                memcpy(q->bits, cur[p].bits, sizeof(q->bits));
                q->bits[step] = (uint8_t)b;
                ++nn;
            }
        }
        /* Keep the best paths, removing duplicates that converge to the same
           register (only the best one can matter). */
        int keep = nn < WSPR_PATHS ? nn : WSPR_PATHS;
        for (int i = 0; i < keep; ++i) {
            int best = i;
            for (int j = i + 1; j < nn; ++j) {
                if (nxt[j].score > nxt[best].score) {
                    best = j;
                }
            }
            if (best != i) {
                path_t t = nxt[i];
                nxt[i] = nxt[best];
                nxt[best] = t;
            }
        }
        /* dedupe by register */
        int w = 0;
        for (int i = 0; i < nn; ++i) {
            bool dup = false;
            for (int j = 0; j < w; ++j) {
                if (nxt[j].reg == nxt[i].reg) {
                    dup = true;
                    break;
                }
            }
            if (!dup && w < WSPR_PATHS) {
                if (w != i) {
                    nxt[w] = nxt[i];
                }
                ++w;
            }
        }
        ncur = w;
        memcpy(cur, nxt, sizeof(path_t) * (size_t)ncur);
        if (ncur == 0) {
            return false;
        }
    }
    memcpy(info, cur[0].bits, WSPR_INFO);
    return true;
}

static float tone_pow(const int16_t *s, float start, float len, float f, int fs)
{
    int i0 = (int)start;
    int n = (int)len;
    if (i0 < 0) { i0 = 0; }
    if (i0 + n > fs * 200) { return 0.0f; }
    /* A windowed Goertzel over the symbol slot. */
    double w = 2.0 * M_PI * f / (double)fs;
    double c = 2.0 * cos(w);
    double s0 = 0.0, s1 = 0.0, s2 = 0.0, wsum = 0.0;
    for (int i = 0; i < n; ++i) {
        double win = 0.5 - 0.5 * cos(2.0 * M_PI * i / (double)(n - 1));
        double x = (double)s[i0 + i] * win;
        s0 = x + c * s1 - s2;
        s2 = s1;
        s1 = s0;
        wsum += win;
    }
    double p = s1 * s1 + s2 * s2 - c * s1 * s2;
    if (p < 0.0) { p = 0.0; }
    return (float)(2.0 * sqrt(p) / (wsum > 0.0 ? wsum : 1.0));
}

/* Sync-weighted score for a candidate base frequency: only the two tones that
   agree with the known sync bit are summed. */
static float wspr_sync_score(const wspr_geo_t *g, const int16_t *a, float f0,
                             int first, int count)
{
    float total = 0.0f;
    for (int k = 0; k < count; ++k) {
        int n = first + k;
        if (n >= WSPR_SYMBOLS) { break; }
        int sb = wspr_sync_bit(n);
        float start = g->symbol_len * (float)n;
        float p0 = tone_pow(a, start, g->symbol_len, f0 + (float)sb * WSPR_TONE_STEP, g->fs);
        float p1 = tone_pow(a, start, g->symbol_len, f0 + (float)(sb + 2) * WSPR_TONE_STEP, g->fs);
        total += p0 + p1;
    }
    return total;
}

int wspr_decode(const wspr_geo_t *g, const int16_t *audio, dsp_result_t *out)
{
    int fs = g->fs;
    /* Coarse: 1 s of audio, 3.9 Hz steps. */
    int nwin = fs;
    int start = g->nsamples / 2;
    if (start + nwin > g->nsamples) {
        start = g->nsamples - nwin;
    }
    float mag = 0.0f;
    float coarse = dsp_scan_peak(audio + start, nwin, fs, 200.0f, 2900.0f, 3.90625f, &mag);
    if (mag < 8.0f) {
        return 0;
    }

    float best_f = coarse;
    float best_s = -1.0f;
    for (int i = -5; i <= 5; ++i) {
        float f = coarse + (float)i * 0.48828125f;
        float sc = wspr_sync_score(g, audio, f, 0, 24);
        if (sc > best_s) {
            best_s = sc;
            best_f = f;
        }
    }
    /* one more pass around the winner, finer */
    float f1 = best_f;
    for (int i = -2; i <= 2; ++i) {
        float f = f1 + (float)i * 0.183105f;
        float sc = wspr_sync_score(g, audio, f, 0, 96);
        if (sc > best_s) {
            best_s = sc;
            best_f = f;
        }
    }

    /* Tone powers for every symbol. */
    static float interleaved[WSPR_BITS];
    float sig = 0.0f;
    for (int n = 0; n < WSPR_SYMBOLS; ++n) {
        float start_n = g->symbol_len * (float)n;
        float p[4];
        for (int t = 0; t < 4; ++t) {
            p[t] = tone_pow(audio, start_n, g->symbol_len,
                            best_f + (float)t * WSPR_TONE_STEP, fs);
        }
        int sb = wspr_sync_bit(n);
        float d = p[2 + sb] - p[sb];
        float sum = p[0] + p[1] + p[2] + p[3] + 1e-6f;
        interleaved[n] = d / sum;
        sig += d > 0 ? d : -d;
    }

    /* Undo the bit-reversal interleaver. */
    static float soft[WSPR_BITS];
    int p = 0;
    for (int i = 0; i < 256 && p < WSPR_BITS; ++i) {
        int j = bitrev8((uint8_t)i);
        if (j < WSPR_BITS) {
            soft[p++] = interleaved[j];
        }
    }

    uint8_t info[WSPR_INFO];
    if (!wspr_fec(soft, info)) {
        return 0;
    }
    uint64_t msg = 0;
    for (int i = 0; i < 50; ++i) {
        msg = (msg << 1) | info[i];
    }
    dsp_result_t *r = out;
    memset(r, 0, sizeof(*r));
    if (!wspr_unpack(msg, r)) {
        return 0;
    }
    float mean = sig / WSPR_SYMBOLS;
    r->snr = (int16_t)(20.0f * log10f(mean / (1.0f - mean + 1e-3f)));
    r->df_hz = (int16_t)best_f;
    r->dt_ms = 0;
    return 1;
}

#ifdef DSP_ENABLE_ENCODE

static uint64_t wspr_pack(const char *call, const char *grid, int dbm)
{
    char field[7];
    memset(field, ' ', 6);
    field[6] = '\0';
    const char *c = call;
    int len = (int)strlen(call);
    int digit_at = (len > 2 && c[2] >= '0' && c[2] <= '9') ? 2 : 3;
    for (int i = 0; i < len && i < 6; ++i) {
        field[i] = c[i];
    }
    if (digit_at == 3 && len <= 5) {
        memmove(field + 1, field, 5);
        field[0] = ' ';
        field[6] = '\0';
    }
    uint32_t n = (uint32_t)idx_of(s_a37, field[0]);
    n = n * 36u + (uint32_t)idx_of(s_a36, field[1]);
    n = n * 10u + (uint32_t)idx_of(s_a36, field[2]);
    n = n * 27u + (uint32_t)idx_of(s_a27, field[3]);
    n = n * 27u + (uint32_t)idx_of(s_a27, field[4]);
    n = n * 27u + (uint32_t)idx_of(s_a27, field[5]);

    int lonf = grid[0] - 'A';
    int latf = grid[1] - 'A';
    int lons = grid[2] - '0';
    int lats = grid[3] - '0';
    uint32_t gp = (uint32_t)(180 * (179 - 10 * lonf - lons) + 10 * latf + lats);
    gp = gp * 128u + (uint32_t)(dbm + 64);
    return ((uint64_t)(n & 0x0FFFFFFFu) << 22) | (uint64_t)(gp & 0x3FFFFFu);
}

size_t wspr_encode(const char *call, const char *grid, int dbm, int16_t *out,
                   size_t cap, int fs, float f0, float amp)
{
    if (strlen(grid) < 4) {
        return 0;
    }
    uint64_t msg = wspr_pack(call, grid, dbm);
    uint8_t bits[50];
    for (int i = 0; i < 50; ++i) {
        bits[i] = (uint8_t)((msg >> (49 - i)) & 1u);
    }
    uint8_t coded[WSPR_BITS];
    uint32_t reg = 0;
    int o = 0;
    for (int i = 0; i < 50 + 31; ++i) {
        uint32_t b = (i < 50) ? bits[i] : 0u;
        reg = (reg << 1) | b;
        int o0, o1;
        conv_out(reg, &o0, &o1);
        coded[o++] = (uint8_t)o0;
        coded[o++] = (uint8_t)o1;
    }
    uint8_t inter[WSPR_BITS];
    int p = 0;
    for (int i = 0; i < 256 && p < WSPR_BITS; ++i) {
        int j = bitrev8((uint8_t)i);
        if (j < WSPR_BITS) {
            inter[j] = coded[p++];
        }
    }
    wspr_geo_t g;
    wspr_geo(&g, fs);
    size_t need = (size_t)g.nsamples;
    if (need > cap) {
        return 0;
    }
    double phase = 0.0;
    size_t idx = 0;
    for (int n = 0; n < WSPR_SYMBOLS; ++n) {
        int tone = wspr_sync_bit(n) + 2 * inter[n];
        double f = (double)f0 + (double)tone * (double)WSPR_TONE_STEP;
        double dw = 2.0 * M_PI * f / (double)fs;
        int len = (int)(g.symbol_len * (double)(n + 1) + 0.5) - (int)(g.symbol_len * (double)n + 0.5);
        for (int i = 0; i < len && idx < need; ++i) {
            out[idx++] = (int16_t)(amp * sin(phase));
            phase += dw;
            if (phase >= 2.0 * M_PI) {
                phase -= 2.0 * M_PI;
            }
        }
    }
    return idx;
}
#endif
