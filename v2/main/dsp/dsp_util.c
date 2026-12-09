/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * Shared decoder helpers: text page, tone measurement, Varicode.
 */
#include <math.h>
#include <string.h>

#include "dsp.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* ------------------------------------------------------------------ text */

void dsp_text_init(dsp_text_t *t, char *buf, int cap)
{
    t->buf = buf;
    t->cap = cap;
    t->len = 0;
    t->dirty = 0;
    if (cap > 0) {
        buf[0] = '\0';
    }
}

void dsp_text_clear(dsp_text_t *t)
{
    t->len = 0;
    t->dirty = 1;
    if (t->cap > 0) {
        t->buf[0] = '\0';
    }
}

/* Keep the last (cap-1) characters.  Dropping a quarter of the page at a time
   keeps the scroll from touching memory on every character. */
void dsp_text_put(dsp_text_t *t, char c)
{
    if (t->cap < 4) {
        return;
    }
    if (c == '\r') {
        return;
    }
    if (c == '\n') {
        c = ' ';
    }
    if (c < 0x20 && c != 0) {
        return;
    }
    if (t->len >= t->cap - 1) {
        int drop = t->cap / 4;
        memmove(t->buf, t->buf + drop, (size_t)(t->len - drop));
        t->len -= drop;
    }
    t->buf[t->len++] = c;
    t->buf[t->len] = '\0';
    t->dirty = 1;
}

/* ------------------------------------------------------------- tone tools */

float dsp_tone_power(const int16_t *s, int n, float freq, int fs)
{
    if (n <= 8 || fs <= 0) {
        return 0.0f;
    }
    double w = 2.0 * M_PI * freq / (double)fs;
    double c = 2.0 * cos(w);
    double s0 = 0.0, s1 = 0.0, s2 = 0.0;
    double wsum = 0.0;
    for (int i = 0; i < n; ++i) {
        double win = 0.5 - 0.5 * cos(2.0 * M_PI * i / (double)(n - 1));
        double x = (double)s[i] * win;
        s0 = x + c * s1 - s2;
        s2 = s1;
        s1 = s0;
        wsum += win;
    }
    double p = s1 * s1 + s2 * s2 - c * s1 * s2;
    if (p < 0.0) {
        p = 0.0;
    }
    if (wsum <= 0.0) {
        return 0.0f;
    }
    return (float)(2.0 * sqrt(p) / wsum);
}

void dsp_tone_iq(const int16_t *s, int n, float freq, int fs,
                 float *out_i, float *out_q)
{
    double w = 2.0 * M_PI * freq / (double)fs;
    double si = 0.0, sq = 0.0;
    for (int i = 0; i < n; ++i) {
        double ph = w * i;
        si += (double)s[i] * cos(ph);
        sq -= (double)s[i] * sin(ph);
    }
    if (out_i) { *out_i = (float)(si / n); }
    if (out_q) { *out_q = (float)(sq / n); }
}

float dsp_scan_peak(const int16_t *s, int n, int fs, float lo, float hi,
                    float step, float *mag)
{
    float best = lo;
    float best_m = -1.0f;
    for (float f = lo; f <= hi; f += step) {
        float m = dsp_tone_power(s, n, f, fs);
        if (m > best_m) {
            best_m = m;
            best = f;
        }
    }
    if (mag) {
        *mag = best_m;
    }
    return best;
}

/* --------------------------------------------------------------- Varicode */

/* PSK31 Varicode, ASCII 0..127, transmitted left bit first (ARRL PSK31
   specification).  A "00" separates characters. */
static const char *const s_varicode[128] = {
    "1010101011", "1011011011", "1011101101", "1101110111",   /* NUL SOH STX ETX */
    "1011101011", "1101011111", "1011101111", "1011111101",   /* EOT ENQ ACK BEL */
    "1011111111", "11101111",   "11101",      "1101101111",   /* BS  HT  LF  VT  */
    "1011011101", "11111",      "1101110101", "1110101011",   /* FF  CR  SO  SI  */
    "1011110111", "1011110101", "1110101101", "1110101111",   /* DLE DC1 DC2 DC3 */
    "1101011011", "1101101011", "1101101101", "1101010111",   /* DC4 NAK SYN ETB */
    "1101111011", "1101111101", "1110110111", "1101010101",   /* CAN EM  SUB ESC */
    "1101011101", "1110111011", "1011111011", "1101111111",   /* FS  GS  RS  US  */
    "1",          "111111111",  "101011111",  "111110101",    /* SP  !  "   #    */
    "111011011",  "1011010101", "1010111011", "101111111",    /* $   %  &   '    */
    "11111011",   "11110111",   "101101111",  "111011111",    /* (   )  *   +    */
    "1110101",    "110101",     "1010111",    "110101111",    /* ,   -  .   /    */
    "10110111",   "10111101",   "11101101",   "11111111",     /* 0   1  2   3    */
    "101110111",  "101011011",  "101101011",  "110101101",    /* 4   5  6   7    */
    "110101011",  "110110111",  "11110101",   "110111101",    /* 8   9  :   ;    */
    "111101101",  "1010101",    "111010111",  "1010101111",   /* <   =  >   ?    */
    "1010111101", "1111101",    "11101011",   "10101101",     /* @   A  B   C    */
    "10110101",   "1110111",    "11011011",   "11111101",     /* D   E  F   G    */
    "101010101",  "1111111",    "111111101",  "101111101",    /* H   I  J   K    */
    "11010111",   "10111011",   "11011101",   "10101011",     /* L   M  N   O    */
    "11010101",   "111011101",  "10101111",   "1101111",      /* P   Q  R   S    */
    "1101101",    "101010111",  "110110101",  "101011101",    /* T   U  V   W    */
    "101110101",  "101111011",  "1010101101", "111110111",    /* X   Y  Z   [    */
    "111101111",  "111111011",  "1010111111", "101101101",    /* \   ]  ^   _    */
    "1011011111", "1011",       "1011111",    "101111",       /* `   a  b   c    */
    "101101",     "11",         "111101",     "1011011",      /* d   e  f   g    */
    "101011",     "1101",       "111101011",  "10111111",     /* h   i  j   k    */
    "11011",      "111011",     "1111",       "111",          /* l   m  n   o    */
    "111111",     "110111111",  "10101",      "10111",        /* p   q  r   s    */
    "101",        "110111",     "1111011",    "1101011",      /* t   u  v   w    */
    "11011111",   "1011101",    "111010101",  "1010110111",   /* x   y  z   {    */
    "110111011",  "1010110101", "1011010111", "1110110101",   /* |   }  ~  DEL   */
};

const char *dsp_varicode_of(char c)
{
    int i = (unsigned char)c;
    if (i < 0 || i > 127) {
        return NULL;
    }
    return s_varicode[i];
}

char dsp_varicode_decode(uint32_t code)
{
    if (code == 0) {
        return 0;
    }
    for (int i = 0; i < 128; ++i) {
        const char *v = s_varicode[i];
        uint32_t n = 0;
        for (const char *p = v; *p; ++p) {
            n = (n << 1) | (uint32_t)(*p - '0');
        }
        if (n == code) {
            return (char)i;
        }
    }
    return 0;
}
