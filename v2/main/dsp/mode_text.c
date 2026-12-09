/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "mode_text.h"

/* ------------------------------------------------------------------- CW */

static const struct {
    const char *code;
    char ch;
} s_morse[] = {
    {".-", 'A'}, {"-...", 'B'}, {"-.-.", 'C'}, {"-..", 'D'}, {".", 'E'},
    {"..-.", 'F'}, {"--.", 'G'}, {"....", 'H'}, {"..", 'I'}, {".---", 'J'},
    {"-.", 'N'}, {"-.-", 'K'}, {".-..", 'L'}, {"--", 'M'}, {"---", 'O'},
    {".--.", 'P'}, {"--.-", 'Q'}, {".-.", 'R'}, {"...", 'S'}, {"-", 'T'},
    {"..-", 'U'}, {"...-", 'V'}, {".--", 'W'}, {"-..-", 'X'}, {"-.--", 'Y'},
    {"--..", 'Z'}, {"-----", '0'}, {".----", '1'}, {"..---", '2'},
    {"...--", '3'}, {"....-", '4'}, {".....", '5'}, {"-....", '6'},
    {"--...", '7'}, {"---..", '8'}, {"----.", '9'}, {".-.-.-", '.'},
    {"--..--", ','}, {"..--..", '?'}, {"-.-.--", '!'}, {"-..-.", '/'},
    {"-....-", '-'}, {"-.--.", '('}, {"-.--.-", ')'}, {"---...", ':'},
    {"-.-.-.", ';'}, {"-...-", '='}, {".-.-.", '+'},
};

#define MORSE_COUNT ((int)(sizeof(s_morse) / sizeof(s_morse[0])))

void cw_init(cw_t *d, int fs)
{
    memset(d, 0, sizeof(*d));
    d->fs = fs;
    d->block = fs / 50;       /* 20 ms */
    cw_reset(d);
}

void cw_reset(cw_t *d)
{
    d->noise = 8.0f;
    d->key = false;
    d->mark_ms = 0;
    d->gap_ms = 0;
    d->letter_done = false;
    d->word_done = false;
    d->len = 0;
    d->level = 0;
    d->peak = 100.0f;
}

static char morse_char(const char *code)
{
    for (int i = 0; i < MORSE_COUNT; ++i) {
        if (!strcmp(code, s_morse[i].code)) {
            return s_morse[i].ch;
        }
    }
    return '?';
}

static int cw_block_ms(const cw_t *d)
{
    return (d->block * 1000) / d->fs;
}

static void cw_process(cw_t *d, const int16_t *s, text_put_fn put, void *ctx)
{
    float mag = 0.0f;
    for (int f = 500; f <= 900; f += 50) {
        float m = dsp_tone_power(s, d->block, (float)f, d->fs);
        if (m > mag) {
            mag = m;
        }
    }
    int lvl = (int)(mag * 0.4f);
    if (lvl > 100) { lvl = 100; }
    d->level = lvl;

    if (mag > d->peak) {
        d->peak = mag;
    } else {
        d->peak *= 0.995f;
    }
    float thr = d->noise * 2.0f + 12.0f;
    float thr2 = d->peak * 0.30f;
    if (thr2 > thr) {
        thr = thr2;
    }
#ifdef TEXT_DEBUG
    static int dbg;
    if ((dbg++ % 10) == 0) { fprintf(stderr, "mag %.0f noise %.0f thr %.0f key %d\n", mag, d->noise, thr, d->key); }
#endif
    bool key = d->key;
    if (!d->key && mag > thr) {
        key = true;
    } else if (d->key && mag < thr * 0.6f) {
        key = false;
    }
    if (!key && mag < thr) {
        d->noise = d->noise * 0.95f + mag * 0.05f;
    }

    int ms = cw_block_ms(d);
    if (key) {
        if (!d->key) {
            d->mark_ms = 0;
            d->gap_ms = 0;
            d->letter_done = false;
            d->word_done = false;
        }
        d->mark_ms += ms;
    } else {
        if (d->key) {
            if (d->mark_ms >= ms && d->len < 9) {
                d->code[d->len++] = (d->mark_ms >= ms * 5) ? '-' : '.';
            }
            d->mark_ms = 0;
        }
        d->gap_ms += ms;
        if (d->gap_ms >= ms * 6 && d->len > 0 && !d->letter_done) {
            d->code[d->len] = '\0';
            put(ctx, morse_char(d->code));
            d->len = 0;
            d->letter_done = true;
        }
        if (d->gap_ms >= ms * 14 && !d->word_done) {
            put(ctx, ' ');
            d->word_done = true;
        }
    }
    d->key = key;
}

void cw_feed(cw_t *d, const int16_t *s, int n, text_put_fn put, void *ctx)
{
    int i = 0;
    while (i + d->block <= n) {
        cw_process(d, s + i, put, ctx);
        i += d->block;
    }
}

/* ----------------------------------------------------------------- RTTY */

static const char s_baudot_letters[32] = {
    '\0', 'E', '\n', 'A', ' ', 'S', 'I', 'U', '\r', 'D', 'R', 'J',
    'N', 'F', 'C', 'K', 'T', 'Z', 'L', 'W', 'H', 'Y', 'P', 'Q',
    'O', 'B', 'G', 0x01, 'M', 'X', 'V', 0x02,
};

static const char s_baudot_figs[32] = {
    '\0', '3', '\n', '-', ' ', '\'', '8', '7', '\r', '$', '4', '\a',
    ',', '!', ':', '(', '5', '"', ')', '2', '#', '6', '0', '1',
    '9', '?', '&', 0x01, '.', '/', ';', 0x02,
};

void rtty_init(rtty_t *d, int fs)
{
    memset(d, 0, sizeof(*d));
    d->fs = fs;
    d->bit_samples = (fs * 22) / 1000;      /* 45.45 baud */
    d->mark_hz = 2125;
    d->shift_hz = 170;
    rtty_reset(d);
}

void rtty_reset(rtty_t *d)
{
    d->acc = 0;
    d->state = 0;
    d->bitcount = 0;
    d->data = 0;
    d->figs = false;
    d->level = 0;
}

static void baudot_put(rtty_t *d, uint8_t code, text_put_fn put, void *ctx)
{
    code &= 0x1Fu;
    if (code == 0x1B) {
        d->figs = true;
        return;
    }
    if (code == 0x1F) {
        d->figs = false;
        return;
    }
    char c = d->figs ? s_baudot_figs[code] : s_baudot_letters[code];
    if (c) {
        put(ctx, c);
    }
}

void rtty_feed(rtty_t *d, const int16_t *s, int n, text_put_fn put, void *ctx)
{
    int i = 0;
    while (i < n) {
        int take = d->bit_samples - d->acc;
        if (take > n - i) {
            take = n - i;
        }
        d->acc += take;
        i += take;
        if (d->acc < d->bit_samples) {
            break;
        }
        d->acc = 0;
        float mark = dsp_tone_power(s + i - d->bit_samples, d->bit_samples,
                                    (float)d->mark_hz, d->fs);
        float space = dsp_tone_power(s + i - d->bit_samples, d->bit_samples,
                                     (float)(d->mark_hz + d->shift_hz), d->fs);
        float peak = mark > space ? mark : space;
        int lvl = (int)(peak * 0.4f);
        if (lvl > 100) { lvl = 100; }
        d->level = lvl;

        int bit = (mark >= space) ? 1 : 0;
        if (peak < 12.0f) {
            bit = 1;
        }
        switch (d->state) {
        case 0:
            if (bit == 0) {
                d->state = 1;
                d->bitcount = 0;
                d->data = 0;
            }
            break;
        case 1:
            d->data |= (uint8_t)(bit << d->bitcount);
            if (++d->bitcount >= 5) {
                d->state = 2;
            }
            break;
        default:
            /* stop bit: one */
            if (bit == 1) {
                baudot_put(d, d->data, put, ctx);
            }
            d->state = 0;
            break;
        }
    }
}

#ifdef DSP_ENABLE_ENCODE

static const char *morse_of(char c)
{
    for (int i = 0; i < MORSE_COUNT; ++i) {
        if (s_morse[i].ch == c) {
            return s_morse[i].code;
        }
    }
    return NULL;
}

size_t cw_encode(const char *text, int16_t *out, size_t cap, int fs, float f0,
                 float amp, int wpm)
{
    int dot = (int)((float)fs * 1.2f / (float)wpm + 0.5f);
    size_t o = 0;
    float phase = 0.0f;
    float w = 2.0f * (float)M_PI * f0 / (float)fs;
    int gap = 0;

    for (const char *p = text; *p; ++p) {
        if (*p == ' ') {
            gap = dot * 4;
            for (int i = 0; i < gap && o < cap; ++i) {
                out[o++] = 0;
            }
            continue;
        }
        const char *m = morse_of(*p);
        if (!m) {
            continue;
        }
        for (int i = 0; i < gap && o < cap; ++i) {
            out[o++] = 0;
        }
        gap = 0;
        for (const char *q = m; *q; ++q) {
            int len = (*q == '-') ? dot * 3 : dot;
            for (int i = 0; i < len && o < cap; ++i) {
                out[o++] = (int16_t)(amp * sinf(phase));
                phase += w;
                if (phase > 2.0f * (float)M_PI) {
                    phase -= 2.0f * (float)M_PI;
                }
            }
            for (int i = 0; i < dot && o < cap; ++i) {
                out[o++] = 0;
            }
        }
        gap = 0;
        for (int i = 0; i < dot * 2 && o < cap; ++i) {   /* letter gap */
            out[o++] = 0;
        }
    }
    return o;
}

static int baudot_code(char c, bool *figs)
{
    for (int i = 0; i < 32; ++i) {
        if (s_baudot_letters[i] == c && i > 0) {
            *figs = false;
            return i;
        }
    }
    for (int i = 0; i < 32; ++i) {
        if (s_baudot_figs[i] == c && i > 0) {
            *figs = true;
            return i;
        }
    }
    return -1;
}

size_t rtty_encode(const char *text, int16_t *out, size_t cap, int fs,
                   float mark, float space, float amp)
{
    int bit = (fs * 22) / 1000;
    size_t o = 0;
    bool figs = false;
    float phase = 0.0f;

    for (const char *p = text; *p && o < cap; ++p) {
        bool want_figs = figs;
        int code = baudot_code(*p, &want_figs);
        if (code < 0) {
            continue;
        }
        if (want_figs != figs) {
            int shift = want_figs ? 0x1B : 0x1F;
            figs = want_figs;
            /* emit shift code with start/stop */
            int bits[8] = {0, 0, 0, 0, 0, 0, 0, 0};
            bits[1] = shift & 1;
            bits[2] = (shift >> 1) & 1;
            bits[3] = (shift >> 2) & 1;
            bits[4] = (shift >> 3) & 1;
            bits[5] = (shift >> 4) & 1;
            bits[6] = 1;
            for (int b = 0; b < 8; ++b) {
                float f = bits[b] ? mark : space;
                float w = 2.0f * (float)M_PI * f / (float)fs;
                for (int i = 0; i < bit && o < cap; ++i) {
                    out[o++] = (int16_t)(amp * sinf(phase));
                    phase += w;
                    if (phase > 2.0f * (float)M_PI) { phase -= 2.0f * (float)M_PI; }
                }
            }
        }
        int bits[8] = {0, 0, 0, 0, 0, 0, 1, 1};
        bits[1] = code & 1;
        bits[2] = (code >> 1) & 1;
        bits[3] = (code >> 2) & 1;
        bits[4] = (code >> 3) & 1;
        bits[5] = (code >> 4) & 1;
        for (int b = 0; b < 8; ++b) {
            float f = bits[b] ? mark : space;
            float w = 2.0f * (float)M_PI * f / (float)fs;
            for (int i = 0; i < bit && o < cap; ++i) {
                out[o++] = (int16_t)(amp * sinf(phase));
                phase += w;
                if (phase > 2.0f * (float)M_PI) { phase -= 2.0f * (float)M_PI; }
            }
        }
    }
    return o;
}
#endif
