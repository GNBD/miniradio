/*
 * SPDX-License-Identifier: MIT
 *
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * Spectrum, decode refresh and hint overlay.
 *
 * This source file is licensed under the MIT License.
 */
#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include <stdlib.h>
#include "display.h"
#include "ui.h"
#include "ui_custom.h"
#include "ui_runtime.h"
#include "eibi.h"
#include "decode.h"
#include "ui_int.h"

static void scan_freq_str(uint32_t hz, char *buf, size_t n)
{
    if (hz >= 1000000) {
        snprintf(buf, n, "%lu.%02lu", (unsigned long)(hz / 1000000),
                 (unsigned long)((hz / 10000) % 100));
    } else {
        snprintf(buf, n, "%lu", (unsigned long)(hz / 1000));
    }
}

static void scan_graph(int x, int y, int w, int h, const uint8_t *values,
                       int count, uint16_t color)
{
    display_fill_round_rect(x, y, w, h, 4, UI_BG);
    for (int i = 1; i < 3; ++i) {
        display_fill_rect(x, y + h * i / 3, (uint16_t)w, 1, UI_LINE);
    }
    if (count <= 0 || w <= 0) {
        return;
    }

    /* 관측 최소/최대에 맞춰 자동 스케일 → 낮은 신호와 높은 신호 대비 강조 */
    int vmin = 255;
    int vmax = 0;
    for (int i = 0; i < count; ++i) {
        if (values[i] < vmin) { vmin = values[i]; }
        if (values[i] > vmax) { vmax = values[i]; }
    }
    if (vmax - vmin < 6) {
        vmax = vmin + 6;
    }
    int span = vmax - vmin;
    if (span < 1) {
        span = 1;
    }

    for (int px = 0; px < w; ++px) {
        int i0 = px * count / w;
        int i1 = (px + 1) * count / w;
        if (i1 <= i0) {
            i1 = i0 + 1;
        }
        int peak = vmin;
        for (int i = i0; i < i1 && i < count; ++i) {
            if (values[i] > peak) {
                peak = values[i];
            }
        }
        int rel = peak - vmin;
        if (rel < 0) {
            rel = 0;
        }
        int bh = rel * (h - 1) / span;
        if (bh > 0) {
            display_fill_rect((int16_t)(x + px), (int16_t)(y + h - bh), 1,
                              (uint16_t)bh, color);
        }
    }
}

void ui_draw_spectrum(const ui_state_t *s, const char *band, uint32_t min_hz,
                      uint32_t max_hz, const uint8_t *rssi,
                      const uint8_t *snr, int count, int index, int cursor,
                      bool done)
{
    (void)band;
    ui_draw_all(s);

    display_fill_rect(42, 0, 62, HDR_H - 1, UI_BG);
    display_draw_text(44, 6, "SCAN", DISPLAY_FONT_TINY, UI_ACC, UI_BG,
                      DISPLAY_DATUM_TL);
    char pct[8];
    int p = done ? 100 : (count > 0 ? index * 100 / count : 0);
    if (p < 0) { p = 0; }
    if (p > 100) { p = 100; }
    snprintf(pct, sizeof(pct), "%d%%", p);
    display_draw_text(72, 6, pct, DISPLAY_FONT_TINY, UI_MUTED, UI_BG,
                      DISPLAY_DATUM_TL);

    display_fill_rect(0, SIG_Y, UI_W, UI_H - SIG_Y, UI_BG);

    panel(6, 106, 308, 25, 8, UI_PANEL, UI_LINE);
    display_draw_text(10, 108, "S", DISPLAY_FONT_TINY, UI_ACC_HI, UI_PANEL,
                      DISPLAY_DATUM_TL);
    scan_graph(18, 110, 294, 18, rssi, count, UI_ACC_HI);

    panel(6, 133, 308, 25, 8, UI_PANEL, UI_LINE);
    display_draw_text(10, 135, "N", DISPLAY_FONT_TINY, UI_GOLD, UI_PANEL,
                      DISPLAY_DATUM_TL);
    scan_graph(18, 137, 294, 18, snr, count, UI_GOLD);

    /* 커서 위치 (자유 이동) */
    int gx = 18;
    int gw = 294;
    int px = gx;
    if (count > 1) {
        int c = cursor;
        if (c < 0) { c = 0; }
        if (c >= count) { c = count - 1; }
        px = gx + c * (gw - 1) / (count - 1);
    }
    display_fill_rect((int16_t)px, 110, 1, 18, UI_FG);
    display_fill_rect((int16_t)px, 137, 1, 18, UI_FG);

    char lo[16];
    char hi[16];
    scan_freq_str(min_hz, lo, sizeof(lo));
    scan_freq_str(max_hz, hi, sizeof(hi));
    display_draw_text(10, 160, lo, DISPLAY_FONT_TINY, UI_MUTED, UI_BG,
                      DISPLAY_DATUM_TL);
    display_draw_text(UI_W - 10, 160, hi, DISPLAY_FONT_TINY, UI_MUTED, UI_BG,
                      DISPLAY_DATUM_TR);
    if (done) {
        bool empty = true;
        for (int i = 0; i < count; ++i) {
            if (rssi[i] > 10 || snr[i] > 5) {
                empty = false;
                break;
            }
        }
        if (empty) {
            display_draw_text(UI_W / 2, 148, "NO STATIONS",
                              DISPLAY_FONT_TINY, UI_WARN, UI_BG,
                              DISPLAY_DATUM_TC);
        }
    }
}

/* 디코더 / SSTV 오버레이.
   주파수 히어로 카드(45..103)는 그대로 두고, 그 아래
   RSSI/SNR + 눈금자 자리(y104..168)만 덮어쓴다. */
static void sstv_image(int x, int y, int w, int h)
{
    int iw = 0, ih = 0, filled = 0;
    const uint8_t *img = decode_image(&iw, &ih, &filled);
    if (!img || iw <= 0 || ih <= 0) {
        return;
    }
    display_fill_round_rect((int16_t)x, (int16_t)y, (uint16_t)w,
                            (uint16_t)h, 6, UI_BG);
    if (filled <= 0) {
        display_draw_text((int16_t)(x + w / 2), (int16_t)(y + h / 2 - 4),
                          "WAIT", DISPLAY_FONT_TINY, UI_MUTED, UI_BG,
                          DISPLAY_DATUM_TC);
        return;
    }
    int pw = w / iw;
    if (pw < 1) { pw = 1; }
    int ph = h / ih;
    if (ph < 1) { ph = 1; }
    for (int col = 0; col < filled && col < iw; ++col) {
        for (int row = 0; row < ih; ++row) {
            uint8_t v = img[row * iw + col];
            /* 엔벨로프 밝기를 회색조로 */
            uint16_t g = (uint16_t)UI_RGB((v >> 3), (v >> 2), (v >> 3));
            display_fill_rect((int16_t)(x + col * pw),
                              (int16_t)(y + row * ph),
                              (uint16_t)pw, (uint16_t)ph, g);
        }
    }
}

void ui_decode_refresh(void)
{
    const int x = 6;
    const int y = SIG_Y;
    const int w = 308;
    const int h = UI_H - SIG_Y - 2;

    display_fill_rect(0, SIG_Y, UI_W, UI_H - SIG_Y, UI_BG);
    display_fill_round_rect((int16_t)x, (int16_t)y, (uint16_t)w, (uint16_t)h,
                            12, UI_PANEL);
    display_draw_round_rect((int16_t)x, (int16_t)y, (uint16_t)w, (uint16_t)h,
                            12, UI_LINE);

    bool err = strncmp(decode_text(), "ADC ERR", 7) == 0;
    bool sstv = strcmp(decode_mode_str(), "SSTV") == 0;

    char title[32];
    snprintf(title, sizeof(title), "DECODE  %s", decode_mode_str());
    display_draw_text((int16_t)(x + 10), (int16_t)(y + 4), title,
                      DISPLAY_FONT_TINY, UI_ACC_HI, UI_PANEL,
                      DISPLAY_DATUM_TL);

    char st[16];
    snprintf(st, sizeof(st), "%s  GPIO %d", err ? "ERR" : "LIVE",
             decode_gpio());
    display_draw_text((int16_t)(x + w - 10), (int16_t)(y + 4), st,
                      DISPLAY_FONT_TINY,
                      err ? UI_RED : UI_OK, UI_PANEL, DISPLAY_DATUM_TR);

    if (sstv) {
        sstv_image(x + 8, y + 15, w - 16, h - 22);
        return;
    }

    display_draw_text((int16_t)(x + 10), (int16_t)(y + 15), "SIG",
                      DISPLAY_FONT_TINY, UI_MUTED, UI_PANEL,
                      DISPLAY_DATUM_TL);
    bar(x + 32, y + 18, w - 44, 4, decode_level(), 100, UI_OK);

    const char *txt = decode_text();
    int len = (int)strlen(txt);
    const int per = 36;
    int start = len > per * 2 ? len - per * 2 : 0;
    if (len == 0) {
        display_draw_text((int16_t)(x + 10), (int16_t)(y + 26), "WAIT...",
                          DISPLAY_FONT_SMALL, UI_MUTED, UI_PANEL,
                          DISPLAY_DATUM_TL);
    } else {
        for (int i = 0; i < 2 && start < len; ++i) {
            int n = len - start;
            if (n > per) {
                n = per;
            }
            char buf[40];
            memcpy(buf, txt + start, (size_t)n);
            buf[n] = '\0';
            display_draw_text((int16_t)(x + 10), (int16_t)(y + 26 + i * 15),
                              buf, DISPLAY_FONT_SMALL, UI_FG, UI_PANEL,
                              DISPLAY_DATUM_TL);
            start += n;
        }
    }

    display_draw_text((int16_t)(x + 10), (int16_t)(y + h - 10),
                      "TURN:GPIO  CLICK:MODE  HOLD:EXIT",
                      DISPLAY_FONT_TINY, UI_MUTED, UI_PANEL,
                      DISPLAY_DATUM_TL);
}

void ui_draw_decode(const ui_state_t *s)
{
    ui_draw_all(s);
    ui_decode_refresh();
}

void ui_draw_hint(const ui_state_t *s, const char *toast)
{
    if (!toast) {
        ui_draw_adv_signal4b(s);
        return;
    }
    panel(60, 122, 200, 40, 16, UI_PANEL, UI_LINE);
    char buf[32];
    fit_text(buf, sizeof(buf), toast, DISPLAY_FONT_SMALL, 184);
    display_draw_text(160, 134, buf, DISPLAY_FONT_SMALL, UI_FG, UI_PANEL,
                      DISPLAY_DATUM_TC);
}
