/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * Common DSP pieces shared by every decoder in this folder.
 *
 * Nothing here touches ESP-IDF: the same sources build for the firmware and
 * for the host-side decoder tests (test/host).  Audio always arrives as
 * signed 16-bit samples at DSP_FS.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DSP_FS 8000
#define DSP_PI 3.14159265358979f

/* Decode result, one entry of the result ring.  Fixed layout so a copy out of
   the ring is a plain memcpy. */
#define DSP_CALL_LEN 12
#define DSP_GRID_LEN 8
#define DSP_MSG_LEN  46
#define DSP_INFO_LEN 10

typedef struct {
    int16_t year;      /* slot start, UTC; 0 when the clock is not set */
    uint8_t mon, day, hour, min, sec;
    int16_t snr;       /* dB, WSJT convention (2500 Hz) */
    int16_t dt_ms;     /* time offset from the nominal slot, ms */
    int16_t df_hz;     /* audio offset inside the passband, Hz */
    char    call[DSP_CALL_LEN];
    char    grid[DSP_GRID_LEN];
    char    msg[DSP_MSG_LEN];
    char    info[DSP_INFO_LEN];
} dsp_result_t;

/* ---- text page shared by the keyboard modes ---- */

typedef struct {
    char *buf;
    int   cap;
    int   len;
    int   dirty;
} dsp_text_t;

void dsp_text_init(dsp_text_t *t, char *buf, int cap);
void dsp_text_clear(dsp_text_t *t);
void dsp_text_put(dsp_text_t *t, char c);

/* ---- measurement helpers ---- */

/* Amplitude of a single tone (Goertzel, Hann window), same units as samples. */
float dsp_tone_power(const int16_t *s, int n, float freq, int fs);

/* Complex correlation of n samples against freq: |sum x[n] e^-jwt| / n. */
void dsp_tone_iq(const int16_t *s, int n, float freq, int fs,
                 float *out_i, float *out_q);

/* Peak of a coarse scan between lo and hi Hz (step Hz).  Returns frequency and
   sets *mag to the peak amplitude. */
float dsp_scan_peak(const int16_t *s, int n, int fs, float lo, float hi,
                    float step, float *mag);

/* Varicode (PSK31) tables. */
const char *dsp_varicode_of(char c);      /* NULL when not encodable */
char        dsp_varicode_decode(uint32_t code);

/* Grisu-free helpers */
static inline float dsp_absf(float v) { return v < 0 ? -v : v; }
static inline int   dsp_absi(int v)   { return v < 0 ? -v : v; }

#ifdef __cplusplus
}
#endif
