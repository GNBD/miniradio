/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * FT8 / FT4 receive path.  The heavy lifting (Costas sync search, LDPC(174,91)
 * belief propagation, 77-bit message packing) comes from ft8_lib; this file
 * builds its waterfall from the decoder's audio and translates results.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "mode_ft8.h"
#include "ft8lib/constants.h"
#include "ft8lib/encode.h"
#include "ft8lib/message.h"
#include "kissfft/kiss_fftr.h"

#define FREQ_OSR 2
#define TIME_OSR 2
#define MAX_CAND 96
#define LDPC_ITER 25

/* Callsign hash table, so hashed calls in later slots resolve to full calls. */
#define HASH_SLOTS 128
static struct {
    char     call[12];
    uint32_t hash;
    uint8_t  age;
} s_hash[HASH_SLOTS];
static int s_hash_used;

static bool hash_lookup(ftx_callsign_hash_type_t type, uint32_t hash, char *call)
{
    uint8_t shift = (type == FTX_CALLSIGN_HASH_10_BITS) ? 12
                  : (type == FTX_CALLSIGN_HASH_12_BITS ? 10 : 0);
    uint16_t h10 = (uint16_t)((hash >> (12 - shift)) & 0x3FFu);
    int idx = (h10 * 23) % HASH_SLOTS;
    for (int i = 0; i < HASH_SLOTS; ++i) {
        int k = (idx + i) % HASH_SLOTS;
        if (!s_hash[k].call[0]) {
            continue;
        }
        if (((s_hash[k].hash & 0x3FFFFFu) >> shift) == hash) {
            strcpy(call, s_hash[k].call);
            return true;
        }
    }
    call[0] = '\0';
    return false;
}

static void hash_save(const char *call, uint32_t n22)
{
    uint16_t h10 = (uint16_t)((n22 >> 12) & 0x3FFu);
    int idx = (h10 * 23) % HASH_SLOTS;
    for (int i = 0; i < HASH_SLOTS; ++i) {
        int k = (idx + i) % HASH_SLOTS;
        if (!s_hash[k].call[0] || !strcmp(s_hash[k].call, call)) {
            snprintf(s_hash[k].call, sizeof(s_hash[k].call), "%s", call);
            s_hash[k].hash = n22;
            s_hash[k].age = 0;
            s_hash_used++;
            return;
        }
    }
}

static ftx_callsign_hash_interface_t s_hash_if = {
    .lookup_hash = hash_lookup,
    .save_hash = hash_save,
};

static float proto_symbol(int proto)
{
    return (proto == FTX_PROTO_FT4) ? FT4_SYMBOL_PERIOD : FT8_SYMBOL_PERIOD;
}

static float proto_slot(int proto)
{
    return (proto == FTX_PROTO_FT4) ? FT4_SLOT_TIME : FT8_SLOT_TIME;
}

int ftx_slot_samples(int proto, int fs)
{
    return (int)(proto_slot(proto) * fs + 0.5f);
}

size_t ftx_need(int proto, int fs)
{
    float sym = proto_symbol(proto);
    int block = (int)(fs * sym);
    int f_osr = (proto == FTX_PROTO_JS8) ? 1 : FREQ_OSR;
    int nfft = block * f_osr;
    int min_bin = (int)(FTX_MIN_HZ * sym);
    int max_bin = (int)(FTX_MAX_HZ * sym) + 1;
    int bins = max_bin - min_bin;
    int blocks = (int)(proto_slot(proto) / sym);
    size_t mag = (size_t)blocks * TIME_OSR * (size_t)f_osr * (size_t)bins;
    size_t fft = 0;
    kiss_fftr_alloc(nfft, 0, NULL, &fft);
    return mag + 3 * (size_t)nfft * sizeof(float) + fft +
           (sizeof(kiss_fft_cpx) * (size_t)(nfft / 2 + 1) +
            sizeof(float) * (size_t)nfft) + 512;
}

static float hann_i(int i, int n)
{
    float x = sinf((float)M_PI * (float)i / (float)n);
    return x * x;
}

bool ftx_init(ftx_t *d, void *mem, size_t cap, int proto, int fs)
{
    if (!d || !mem || cap < ftx_need(proto, fs)) {
        return false;
    }
    memset(d, 0, sizeof(*d));
    d->proto = proto;
    d->fs = fs;
    d->symbol_period = proto_symbol(proto);
    d->block_size = (int)((float)fs * d->symbol_period);
    d->subblock = d->block_size / TIME_OSR;
    d->nfft = d->block_size * ((proto == FTX_PROTO_JS8) ? 1 : FREQ_OSR);
    d->min_bin = (int)(FTX_MIN_HZ * d->symbol_period);
    d->max_bin = (int)(FTX_MAX_HZ * d->symbol_period) + 1;
    d->num_bins = d->max_bin - d->min_bin;
    d->max_blocks = (int)(proto_slot(proto) / d->symbol_period);

    uint8_t *p = (uint8_t *)mem;
    int f_osr = (proto == FTX_PROTO_JS8) ? 1 : FREQ_OSR;
    size_t mag = (size_t)d->max_blocks * TIME_OSR * (size_t)f_osr * (size_t)d->num_bins;
    d->wf.mag = (WF_ELEM_T *)p;
    p += mag;
    d->window = (float *)p;
    p += (size_t)d->nfft * sizeof(float);
    d->frame = (float *)p;
    p += (size_t)d->nfft * sizeof(float);
    d->blk = (float *)p;
    p += (size_t)d->block_size * sizeof(float) +
         (sizeof(kiss_fft_cpx) * (size_t)(d->nfft / 2 + 1) +
          sizeof(float) * (size_t)d->nfft);

    size_t fft_size = 0;
    kiss_fftr_alloc(d->nfft, 0, NULL, &fft_size);
    d->fft_cfg = kiss_fftr_alloc(d->nfft, 0, p, &fft_size);
    d->fft_mem = p;
    if (!d->fft_cfg) {
        return false;
    }

    float norm = 2.0f / (float)d->nfft;
    for (int i = 0; i < d->nfft; ++i) {
        d->window[i] = norm * hann_i(i, d->nfft);
    }
    memset(d->frame, 0, (size_t)d->nfft * sizeof(float));

    d->wf.protocol = (proto == FTX_PROTO_FT4) ? FTX_PROTOCOL_FT4 : FTX_PROTOCOL_FT8;
    if (proto == FTX_PROTO_JS8) {
        d->wf.protocol = FTX_PROTOCOL_FT8;   /* same geometry, JS8 sync is ours */
    }
    d->wf.num_blocks = 0;
    d->wf.num_bins = d->num_bins;
    d->wf.time_osr = TIME_OSR;
    d->wf.freq_osr = f_osr;
    d->wf.max_blocks = d->max_blocks;
    d->wf.block_stride = TIME_OSR * f_osr * d->num_bins;
    return true;
}

void ftx_reset(ftx_t *d)
{
    if (!d) {
        return;
    }
    d->wf.num_blocks = 0;
    d->fill = 0;
    memset(d->frame, 0, (size_t)d->nfft * sizeof(float));
}

static void ftx_block(ftx_t *d, const float *frame)
{
    if (d->wf.num_blocks >= d->wf.max_blocks) {
        return;
    }
    int offset = d->wf.num_blocks * d->wf.block_stride;
    int pos = 0;
    for (int ts = 0; ts < TIME_OSR; ++ts) {
        kiss_fft_cpx *freq = (kiss_fft_cpx *)(d->blk + d->block_size);
        float *timed = (float *)(freq + d->nfft / 2 + 1);
        for (int i = 0; i < d->nfft - d->subblock; ++i) {
            d->frame[i] = d->frame[i + d->subblock];
        }
        for (int i = d->nfft - d->subblock; i < d->nfft; ++i) {
            d->frame[i] = frame[pos++];
        }
        for (int i = 0; i < d->nfft; ++i) {
            timed[i] = d->window[i] * d->frame[i];
        }
        kiss_fftr((kiss_fftr_cfg)d->fft_cfg, timed, freq);
        for (int fs_sub = 0; fs_sub < d->wf.freq_osr; ++fs_sub) {
            for (int bin = d->min_bin; bin < d->max_bin; ++bin) {
                int src = bin * d->wf.freq_osr + fs_sub;
                float re = freq[src].r;
                float im = freq[src].i;
                float m2 = re * re + im * im;
                float db = 10.0f * log10f(1e-12f + m2);
                int scaled = (int)(2.0f * db + 240.0f);
                if (scaled < 0) { scaled = 0; }
                if (scaled > 255) { scaled = 255; }
                d->wf.mag[offset++] = (WF_ELEM_T)scaled;
            }
        }
    }
    d->wf.num_blocks++;
}

void ftx_feed(ftx_t *d, const int16_t *s, int n)
{
    int i = 0;
    while (i < n) {
        int need = d->block_size - d->fill;
        int take = (n - i) < need ? (n - i) : need;
        float *blk = d->blk;
        for (int k = 0; k < take; ++k) {
            blk[d->fill + k] = (float)s[i + k] * (1.0f / 32768.0f);
        }
        d->fill += take;
        i += take;
        if (d->fill < d->block_size) {
            break;
        }
        d->fill = 0;
        ftx_block(d, blk);
    }
}

/* Fill call/grid/message fields from a decoded message text. */
static void parse_text(const char *text, dsp_result_t *r)
{
    snprintf(r->msg, sizeof(r->msg), "%s", text);
    r->call[0] = '\0';
    r->grid[0] = '\0';
    const char *p = text;
    while (*p) {
        while (*p == ' ') { p++; }
        if (!*p) { break; }
        const char *e = p;
        while (*e && *e != ' ') { e++; }
        int len = (int)(e - p);
        char tok[16];
        if (len >= (int)sizeof(tok)) { len = (int)sizeof(tok) - 1; }
        memcpy(tok, p, (size_t)len);
        tok[len] = '\0';
        /* grid: two letters A-R, two digits */
        bool is_grid = (len == 4 && tok[0] >= 'A' && tok[0] <= 'R' &&
                        tok[1] >= 'A' && tok[1] <= 'R' &&
                        tok[2] >= '0' && tok[2] <= '9' &&
                        tok[3] >= '0' && tok[3] <= '9');
        bool has_digit = false, has_alpha = false;
        for (int i = 0; i < len; ++i) {
            if (tok[i] >= '0' && tok[i] <= '9') { has_digit = true; }
            if ((tok[i] >= 'A' && tok[i] <= 'Z')) { has_alpha = true; }
        }
        if (!r->call[0] && has_digit && has_alpha &&
            strcmp(tok, "CQ") && strcmp(tok, "DE") && strcmp(tok, "73") &&
            strcmp(tok, "RR73") && strcmp(tok, "RRR")) {
            snprintf(r->call, sizeof(r->call), "%s", tok);
        } else if (is_grid && !r->grid[0]) {
            snprintf(r->grid, sizeof(r->grid), "%s", tok);
        }
        p = e;
    }
}

int ftx_decode(ftx_t *d, dsp_result_t *out, int max)
{
    if (!d || d->wf.num_blocks < d->wf.max_blocks) {
        return 0;
    }
    ftx_candidate_t cands[MAX_CAND];
    int n = ftx_find_candidates(&d->wf, MAX_CAND, cands, 10);
    int got = 0;
    ftx_message_t msg;
    ftx_decode_status_t status;
    char text[FTX_MAX_MESSAGE_LENGTH];
    uint8_t seen[12][FTX_PAYLOAD_LENGTH_BYTES];
    int nseen = 0;

    for (int i = 0; i < n && got < max; ++i) {
        if (!ftx_decode_candidate(&d->wf, &cands[i], LDPC_ITER, &msg, &status)) {
            continue;
        }
        bool dup = false;
        for (int k = 0; k < nseen; ++k) {
            if (memcmp(seen[k], msg.payload, FTX_PAYLOAD_LENGTH_BYTES) == 0) {
                dup = true;
                break;
            }
        }
        if (dup) {
            continue;
        }
        if (nseen < 12) {
            memcpy(seen[nseen++], msg.payload, FTX_PAYLOAD_LENGTH_BYTES);
        }
        ftx_message_offsets_t offs;
        ftx_message_rc_t rc = ftx_message_decode(&msg, &s_hash_if, text, &offs);
        if (rc != FTX_MESSAGE_RC_OK) {
            snprintf(text, sizeof(text), "DECODE %d", (int)rc);
        }
        float f = (float)(d->min_bin + cands[i].freq_offset +
                          (float)cands[i].freq_sub / (float)FREQ_OSR) /
                  d->symbol_period;
        float t = (cands[i].time_offset +
                   (float)cands[i].time_sub / (float)TIME_OSR) * d->symbol_period;
        dsp_result_t *r = &out[got++];
        memset(r, 0, sizeof(*r));
        r->snr = (int16_t)(cands[i].score * 0.5f);
        r->dt_ms = (int16_t)(t * 1000.0f);
        r->df_hz = (int16_t)f;
        parse_text(text, r);
    }
    return got;
}

#ifdef DSP_ENABLE_ENCODE

size_t ftx_encode(int proto, const char *text, int16_t *out, size_t cap, int fs,
                  float f0, float amp)
{
    ftx_message_t msg;
    ftx_message_init(&msg);
    ftx_callsign_hash_interface_t *hif = &s_hash_if;
    ftx_message_rc_t rc = ftx_message_encode(&msg, hif, text);
    if (rc != FTX_MESSAGE_RC_OK) {
        return 0;
    }
    uint8_t tones[FT4_NN];
    memset(tones, 0, sizeof(tones));
    if (proto == FTX_PROTO_FT4) {
        ft4_encode(msg.payload, tones);
    } else {
        ft8_encode(msg.payload, tones);
    }
    int nn = (proto == FTX_PROTO_FT4) ? FT4_NN : FT8_NN;
    float sym = (proto == FTX_PROTO_FT4) ? FT4_SYMBOL_PERIOD : FT8_SYMBOL_PERIOD;
    int spb = (int)((float)fs * sym + 0.5f);
    float spacing = 1.0f / sym;
    size_t need = (size_t)spb * (size_t)nn;
    if (need > cap) {
        return 0;
    }
    float phase = 0.0f;
    size_t o = 0;
    for (int s = 0; s < nn; ++s) {
        float f = f0 + (float)tones[s] * spacing;
        float dw = 2.0f * (float)M_PI * f / (float)fs;
        for (int i = 0; i < spb; ++i) {
            float edge = 1.0f;
            if (i < 8) { edge = (float)i / 8.0f; }
            if (i >= spb - 8) { edge = (float)(spb - 1 - i) / 8.0f; }
            out[o++] = (int16_t)(amp * edge * cosf(phase));
            phase += dw;
            if (phase > 2.0f * (float)M_PI) {
                phase -= 2.0f * (float)M_PI;
            }
        }
    }
    return o;
}
#endif
