/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 *
 * PC-side decoder tests.
 *
 * Every mode is exercised end to end: a reference modulator writes a real
 * 16-bit WAV file, the file is read back and handed to the same decoder the
 * firmware runs, and the decoded text is compared with what was sent.  This
 * checks the DSP chain, not just the tables.
 *
 * Build:  make -C test/host
 * Run:    ./test/host/run   (writes out/*.wav)
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "dsp.h"
#include "wav.h"

#include "mode_psk31.h"
#include "mode_ft8.h"
#include "mode_wspr.h"
#include "mode_js8.h"
#include "mode_olivia.h"
#include "mode_text.h"

typedef struct {
    const char *name;
    int total;
    int pass;
    double ms;
} stat_t;

static stat_t g_stat[16];
static int g_nstat;

static stat_t *st(const char *name)
{
    for (int i = 0; i < g_nstat; ++i) {
        if (!strcmp(g_stat[i].name, name)) {
            return &g_stat[i];
        }
    }
    stat_t *s = &g_stat[g_nstat++];
    s->name = name;
    s->total = s->pass = 0;
    s->ms = 0;
    return s;
}

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

static void check(const char *mode, const char *what, bool ok,
                  const char *want, const char *got)
{
    stat_t *s = st(mode);
    s->total++;
    if (ok) {
        s->pass++;
        printf("  [ ok ] %-34s %s\n", what, got ? got : "");
    } else {
        printf("  [FAIL] %-34s want \"%s\" got \"%s\"\n", what,
               want ? want : "", got ? got : "");
    }
}

/* ---------------------------------------------------------------- PSK31 */

#define FTX_SLOT_MAX (DSP_FS * 16)

static char s_text[4096];

static void put_text(void *ctx, char c)
{
    (void)ctx;
    size_t n = strlen(s_text);
    if (n + 1 < sizeof(s_text)) {
        s_text[n] = c;
        s_text[n + 1] = '\0';
    }
}

static void test_psk31(void)
{
    const int fs = DSP_FS;
    const char *msg = "CQ CQ DE GNBD GNBD PSE K";
    static int16_t buf[DSP_FS * 24];
    size_t n = psk31_encode(msg, buf, sizeof(buf) / 2, fs, 1000.0f, 9000.0f);
    if (!n) {
        check("PSK31", "encode", false, msg, "");
        return;
    }
    add_noise(buf, n, 1200.0f, 7);
    wav_write("out/psk31.wav", buf, n, fs);

    size_t rn = 0;
    int rfs = 0;
    int16_t *audio = wav_read("out/psk31.wav", &rn, &rfs);
    if (!audio) {
        check("PSK31", "read wav", false, msg, "");
        return;
    }

    psk31_t d;
    psk31_init(&d, rfs);
    s_text[0] = '\0';
    double t0 = now_ms();
    for (size_t i = 0; i < rn; i += 160) {
        int k = (int)((rn - i) < 160 ? (rn - i) : 160);
        psk31_feed(&d, audio + i, k, put_text, NULL);
    }
    double dt = now_ms() - t0;
    st("PSK31")->ms += dt;
    free(audio);

    printf("PSK31 decoded (%.1f ms, %.0f x realtime): %s\n", dt,
           (double)rn / fs * 1000.0 / (dt > 0.01 ? dt : 0.01), s_text);
    check("PSK31", "text", strstr(s_text, "CQ CQ DE GNBD") != NULL, msg, s_text);
}

/* ------------------------------------------------------------------- FT8 */

static void test_ft8(void)
{
    const int fs = DSP_FS;
    const char *msg = "CQ DS1ABC PM95";
    static int16_t slot[FTX_SLOT_MAX];
    static int16_t audio[FTX_SLOT_MAX];

    /* FT8 transmission starts 0.5 s into the 15 s slot. */
    int slot_n = ftx_slot_samples(FTX_PROTO_FT8, fs);
    memset(audio, 0, sizeof(int16_t) * (size_t)slot_n);
    size_t n = ftx_encode(FTX_PROTO_FT8, msg, slot + fs / 2, sizeof(slot) / 2,
                          fs, 1000.0f, 9000.0f);
    if (!n) {
        check("FT8", "encode", false, msg, "");
        return;
    }
    memcpy(audio + fs / 2, slot + fs / 2, n * 2);
    add_noise(audio, (size_t)slot_n, 2500.0f, 11);
    wav_write("out/ft8.wav", audio, (size_t)slot_n, fs);

    size_t rn = 0;
    int rfs = 0;
    int16_t *wav = wav_read("out/ft8.wav", &rn, &rfs);
    if (!wav) {
        check("FT8", "read wav", false, msg, "");
        return;
    }
    size_t need = ftx_need(FTX_PROTO_FT8, rfs);
    void *mem = malloc(need);
    ftx_t d;
    if (!mem || !ftx_init(&d, mem, need, FTX_PROTO_FT8, rfs)) {
        check("FT8", "init", false, msg, "");
        free(mem);
        free(wav);
        return;
    }
    dsp_result_t res[8];
    double t0 = now_ms();
    ftx_feed(&d, wav, (int)rn);
    int got = ftx_decode(&d, res, 8);
    double dt = now_ms() - t0;
    st("FT8")->ms += dt;
    printf("FT8 decoded %d message(s) in %.0f ms\n", got, dt);
    bool ok = false;
    for (int i = 0; i < got; ++i) {
        printf("   %s  snr %d  dt %d ms  df %d Hz  [%s]\n", res[i].call,
               res[i].snr, res[i].dt_ms, res[i].df_hz, res[i].msg);
        if (strstr(res[i].msg, "DS1ABC") && strstr(res[i].msg, "PM95")) {
            ok = true;
        }
    }
    check("FT8", "CQ DS1ABC PM95", ok, msg, got ? res[0].msg : "");
    free(mem);
    free(wav);
}

/* ------------------------------------------------------------------- FT4 */

static void test_ft4(void)
{
    const int fs = DSP_FS;
    const char *msg = "K1ABC DS1ABC R-07";
    static int16_t slot[FTX_SLOT_MAX];
    static int16_t audio[FTX_SLOT_MAX];
    int slot_n = ftx_slot_samples(FTX_PROTO_FT4, fs);
    size_t n = ftx_encode(FTX_PROTO_FT4, msg, slot, sizeof(slot) / 2, fs,
                          1200.0f, 9000.0f);
    if (!n) {
        check("FT4", "encode", false, msg, "");
        return;
    }
    memset(audio, 0, sizeof(int16_t) * (size_t)slot_n);
    memcpy(audio + fs / 2, slot, n * 2);
    add_noise(audio, (size_t)slot_n, 2500.0f, 21);
    wav_write("out/ft4.wav", audio, (size_t)slot_n, fs);

    size_t rn = 0;
    int rfs = 0;
    int16_t *wav = wav_read("out/ft4.wav", &rn, &rfs);
    if (!wav) {
        check("FT4", "read wav", false, msg, "");
        return;
    }
    size_t need = ftx_need(FTX_PROTO_FT4, rfs);
    void *mem = malloc(need);
    ftx_t d;
    dsp_result_t res[8];
    if (!mem || !ftx_init(&d, mem, need, FTX_PROTO_FT4, rfs)) {
        check("FT4", "init", false, msg, "");
        free(mem);
        free(wav);
        return;
    }
    double t0 = now_ms();
    ftx_feed(&d, wav, (int)rn);
    int got = ftx_decode(&d, res, 8);
    double dt = now_ms() - t0;
    st("FT4")->ms += dt;
    printf("FT4 decoded %d message(s) in %.0f ms\n", got, dt);
    bool ok = false;
    for (int i = 0; i < got; ++i) {
        printf("   %s  snr %d  dt %d ms  df %d Hz  [%s]\n", res[i].call,
               res[i].snr, res[i].dt_ms, res[i].df_hz, res[i].msg);
        if (strstr(res[i].msg, "DS1ABC") && strstr(res[i].msg, "-07")) {
            ok = true;
        }
    }
    check("FT4", "K1ABC DS1ABC R-07", ok, msg, got ? res[0].msg : "");
    free(mem);
    free(wav);
}

/* ------------------------------------------------------------------ WSPR */

static int16_t s_wspr_audio[DSP_FS * 116];

static void test_wspr(void)
{
    const int fs = DSP_FS;
    const char *call = "DS1ABC";
    const char *grid = "PM95";
    const int dbm = 30;
    wspr_geo_t g;
    wspr_geo(&g, fs);
    memset(s_wspr_audio, 0, sizeof(s_wspr_audio));
    size_t n = wspr_encode(call, grid, dbm, s_wspr_audio, (size_t)g.nsamples,
                           fs, 900.0f, 9000.0f);
    if (!n) {
        check("WSPR", "encode", false, call, "");
        return;
    }
    add_noise(s_wspr_audio, n, 1500.0f, 31);
    wav_write("out/wspr.wav", s_wspr_audio, n, fs);

    size_t rn = 0;
    int rfs = 0;
    int16_t *wav = wav_read("out/wspr.wav", &rn, &rfs);
    if (!wav) {
        check("WSPR", "read wav", false, call, "");
        return;
    }
    dsp_result_t res[4];
    double t0 = now_ms();
    int got = wspr_decode(&g, wav, res);
    double dt = now_ms() - t0;
    st("WSPR")->ms += dt;
    printf("WSPR decoded %d in %.0f ms\n", got, dt);
    for (int i = 0; i < got; ++i) {
        printf("   %s  %s  snr %d dB  df %d Hz\n", res[i].call, res[i].grid,
               res[i].snr, res[i].df_hz);
    }
    check("WSPR", "DS1ABC PM95 30",
          got > 0 && !strcmp(res[0].call, call) && !strcmp(res[0].grid, grid),
          call, got ? res[0].call : "");
    free(wav);
}

/* ------------------------------------------------------------------- JS8 */

static int js8_run(const char *mode, const char *want, int16_t *audio, int slot_n)
{
    const int fs = DSP_FS;
    size_t rn = 0;
    int rfs = 0;
    int16_t *wav = wav_read("out/js8.wav", &rn, &rfs);
    if (!wav) {
        check("JS8", mode, false, want, "no wav");
        return 0;
    }
    size_t need = ftx_need(FTX_PROTO_JS8, rfs);
    void *mem = malloc(need);
    ftx_t d;
    dsp_result_t res[8];
    if (!mem || !ftx_init(&d, mem, need, FTX_PROTO_JS8, rfs)) {
        check("JS8", mode, false, want, "init");
        free(mem);
        free(wav);
        return 0;
    }
    double t0 = now_ms();
    ftx_feed(&d, wav, (int)rn);
    printf("   wf blocks %d bins %d tos %d fos %d\n", d.wf.num_blocks, d.wf.num_bins, d.wf.time_osr, d.wf.freq_osr);
    int got = js8_decode(&d.wf, res, 8);
    double dt = now_ms() - t0;
    st("JS8")->ms += dt;
    printf("JS8 decoded %d frame(s) in %.0f ms\n", got, dt);
    bool ok = false;
    for (int i = 0; i < got; ++i) {
        printf("   [%s]  snr %d  dt %d ms  df %d Hz\n", res[i].msg, res[i].snr,
               res[i].dt_ms, res[i].df_hz);
        if (strstr(res[i].msg, want)) {
            ok = true;
        }
    }
    check("JS8", mode, ok, want, got ? res[0].msg : "");
    free(mem);
    free(wav);
    (void)audio;
    (void)slot_n;
    return ok;
}

static void test_js8(void)
{
    printf("JS8 LDPC self-test: %d\n", js8_selftest());
    const int fs = DSP_FS;
    int slot_n = ftx_slot_samples(FTX_PROTO_JS8, fs);
    static int16_t audio[FTX_SLOT_MAX];
    static int16_t sig[FTX_SLOT_MAX];

    memset(audio, 0, sizeof(int16_t) * (size_t)slot_n);
    size_t n = js8_encode_heartbeat("K1ABC", "PM95", true, sig,
                                    sizeof(sig) / 2, fs, 1000.0f, 9000.0f);
    if (!n) {
        check("JS8", "encode heartbeat", false, "CQ K1ABC PM95", "");
        return;
    }
    memcpy(audio + fs / 2, sig, n * 2);
    add_noise(audio, (size_t)slot_n, 1200.0f, 41);
    wav_write("out/js8.wav", audio, (size_t)slot_n, fs);
    js8_run("heartbeat", "CQ K1ABC PM95", audio, slot_n);

    memset(audio, 0, sizeof(int16_t) * (size_t)slot_n);
    n = js8_encode_data("HELLO WORLD", sig, sizeof(sig) / 2, fs, 900.0f, 9000.0f);
    if (n) {
        memcpy(audio + fs / 2, sig, n * 2);
        add_noise(audio, (size_t)slot_n, 1200.0f, 43);
        wav_write("out/js8.wav", audio, (size_t)slot_n, fs);
        js8_run("data", "HELLO WORLD", audio, slot_n);
    }
}

/* ------------------------------------------------------------- CW / RTTY */

static void test_cw(void)
{
    const int fs = DSP_FS;
    static int16_t buf[DSP_FS * 12];
    const char *msg = "CQ TEST";
    size_t n = cw_encode(msg, buf, sizeof(buf) / 2, fs, 700.0f, 9000.0f, 20);
    add_noise(buf, n, 1200.0f, 61);
    wav_write("out/cw.wav", buf, n, fs);
    size_t rn = 0;
    int rfs = 0;
    int16_t *wav = wav_read("out/cw.wav", &rn, &rfs);
    if (!wav) {
        check("CW", "text", false, msg, "");
        return;
    }
    cw_t d;
    cw_init(&d, rfs);
    s_text[0] = '\0';
    double t0 = now_ms();
    for (size_t i = 0; i < rn; i += 160) {
        int k = (int)((rn - i) < 160 ? (rn - i) : 160);
        cw_feed(&d, wav + i, k, put_text, NULL);
    }
    st("CW")->ms += now_ms() - t0;
    free(wav);
    printf("CW decoded: %s (level %d)\n", s_text, d.level);
    check("CW", "text", strstr(s_text, "CQ TEST") != NULL, msg, s_text);
}

static void test_rtty(void)
{
    const int fs = DSP_FS;
    static int16_t buf[DSP_FS * 20];
    const char *msg = "RYRY TEST";
    size_t n = rtty_encode(msg, buf, sizeof(buf) / 2, fs, 2125.0f, 2295.0f, 9000.0f);
    add_noise(buf, n, 1500.0f, 63);
    wav_write("out/rtty.wav", buf, n, fs);
    size_t rn = 0;
    int rfs = 0;
    int16_t *wav = wav_read("out/rtty.wav", &rn, &rfs);
    if (!wav) {
        check("RTTY", "text", false, msg, "");
        return;
    }
    rtty_t d;
    rtty_init(&d, rfs);
    s_text[0] = '\0';
    double t0 = now_ms();
    for (size_t i = 0; i < rn; i += 176) {
        int k = (int)((rn - i) < 176 ? (rn - i) : 176);
        rtty_feed(&d, wav + i, k, put_text, NULL);
    }
    st("RTTY")->ms += now_ms() - t0;
    free(wav);
    printf("RTTY decoded: %s\n", s_text);
    check("RTTY", "text", strstr(s_text, "RYRY TEST") != NULL, msg, s_text);
}

/* ---------------------------------------------------------------- Olivia */

static void olivia_case(const char *name, int tones, int bw, const char *msg)
{
    const int fs = DSP_FS;
    static int16_t buf[DSP_FS * 40];
    olivia_cfg_t cfg;
    olivia_cfg(&cfg, tones, bw, fs);
    size_t n = olivia_encode(msg, tones, bw, buf, sizeof(buf) / 2, fs, 1000.0f,
                             9000.0f);
    if (!n) {
        check("Olivia", name, false, msg, "encode");
        return;
    }
    add_noise(buf, n, 1500.0f, 51);
    /* a little tail so the last block can be completed */
    memset(buf + n, 0, sizeof(int16_t) * (size_t)(DSP_FS / 2));
    n += DSP_FS / 2;
    char path[64];
    snprintf(path, sizeof(path), "out/olivia-%s.wav", name);
    wav_write(path, buf, n, fs);

    size_t rn = 0;
    int rfs = 0;
    int16_t *wav = wav_read(path, &rn, &rfs);
    if (!wav) {
        check("Olivia", name, false, msg, "wav");
        return;
    }
    olivia_t d;
    static int16_t win[DSP_FS * 5];
    olivia_init(&d, &cfg, rfs, win, (int)(sizeof(win) / 2));
    s_text[0] = '\0';
    double t0 = now_ms();
    for (size_t i = 0; i < rn; i += 400) {
        int k = (int)((rn - i) < 400 ? (rn - i) : 400);
        olivia_feed(&d, wav + i, k, put_text, NULL);
    }
    double dt = now_ms() - t0;
    st("Olivia")->ms += dt;
    free(wav);
    printf("Olivia %s decoded (%.0f ms): %s\n", name, dt, s_text);
    check("Olivia", name, strstr(s_text, msg) != NULL, msg, s_text);
}

static void test_olivia(void)
{
    olivia_case("8-250", 8, 250, "HELLO OLIVIA");
    olivia_case("16-500", 16, 500, "CQ DE GNBD");
}

/* ------------------------------------------------------------------ main */

int main(void)
{
    printf("miniradio v2 host decoder tests\n");
    test_psk31();
    test_cw();
    test_rtty();
    test_ft8();
    test_ft4();
    test_wspr();
    test_js8();
    test_olivia();

    printf("\n%-8s %6s %6s %10s\n", "mode", "pass", "total", "ms");
    int tp = 0, tt = 0;
    for (int i = 0; i < g_nstat; ++i) {
        printf("%-8s %6d %6d %10.1f\n", g_stat[i].name, g_stat[i].pass,
               g_stat[i].total, g_stat[i].ms);
        tp += g_stat[i].pass;
        tt += g_stat[i].total;
    }
    printf("%-8s %6d %6d\n", "TOTAL", tp, tt);
    return tp == tt ? 0 : 1;
}
