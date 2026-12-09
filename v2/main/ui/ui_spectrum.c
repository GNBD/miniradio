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
#include "app.h"
#include "ui_shell.h"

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

static bool s_dx_full = true;

/* 디코더 전용 대화면.
   상단 한 줄만 주파수 + 모드/상태 헤더로 두고, 나머지 전체를 디코더가 쓴다. */
void ui_decode_force_full(void)
{
    s_dx_full = true;
}

void ui_decode_refresh(void)
{
    /* 화면에 들어올 때만 전체를 지운다. 갱신은 카드 영역만 다시 그려
       지우기/그리기가 패널에 나뉘어 노출되지 않게 한다. */
    if (s_dx_full) {
        display_fill_screen(UI_BG);
        s_dx_full = false;
    } else {
        display_fill_rect(0, 0, UI_W, 18, UI_BG);
        display_fill_rect(6, 21, UI_W - 12, UI_H - 23, UI_PANEL);
    }

    char num[16];
    const char *unit = "";
    ui_fmt_freq(&s_ui, num, sizeof(num), &unit);
    int nw = display_text_width(num, DISPLAY_FONT_SMALL);
    display_draw_text(8, 2, num, DISPLAY_FONT_SMALL, UI_FG, UI_BG,
                      DISPLAY_DATUM_TL);
    display_draw_text((int16_t)(8 + nw + 4), 6, unit, DISPLAY_FONT_TINY,
                      UI_MUTED, UI_BG, DISPLAY_DATUM_TL);

    bool err = strncmp(decode_text(), "ADC ERR", 7) == 0;
    char st[40];
    snprintf(st, sizeof(st), "%s  GPIO %d", decode_mode_str(), decode_gpio());
    display_draw_text(UI_W - 8, 6, st, DISPLAY_FONT_TINY,
                      err ? UI_RED : UI_ACC_HI, UI_BG, DISPLAY_DATUM_TR);
    display_fill_rect(0, 17, UI_W, 1, UI_LINE);

    const int x = 6;
    const int y = 21;
    const int w = UI_W - 12;
    const int h = UI_H - y - 2;
    display_fill_round_rect((int16_t)x, (int16_t)y, (uint16_t)w, (uint16_t)h,
                            10, UI_PANEL);

    const char *mode = decode_mode_str();
    bool sstv = strcmp(mode, "SSTV") == 0;
    bool ft = (strcmp(mode, "FT4") == 0 || strcmp(mode, "FT8") == 0);
    if (ft) {
        /* FT4/FT8: 아직 디코더가 없다 — 골격만 보여 주고 조용히 NO SIGNAL */
        display_draw_round_rect((int16_t)(x + 4), (int16_t)(y + 4),
                                (uint16_t)(w - 8), (uint16_t)(h - 24), 6,
                                UI_LINE);
        display_draw_text((int16_t)(x + 6), (int16_t)(y + 8), mode,
                          DISPLAY_FONT_TINY, UI_ACC_HI, UI_PANEL,
                          DISPLAY_DATUM_TL);
        display_draw_text((int16_t)(x + w - 6), (int16_t)(y + 8), "15 s",
                          DISPLAY_FONT_TINY, UI_MUTED, UI_PANEL,
                          DISPLAY_DATUM_TR);
        for (int i = 0; i < 4; ++i) {
            display_draw_text((int16_t)(x + 10),
                              (int16_t)(y + 24 + i * 12), "--:--  ---",
                              DISPLAY_FONT_TINY, UI_TRACK, UI_PANEL,
                              DISPLAY_DATUM_TL);
        }
        display_draw_text((int16_t)(x + 6), (int16_t)(y + h - 34),
                          "NO SIGNAL", DISPLAY_FONT_SMALL, UI_MUTED, UI_PANEL,
                          DISPLAY_DATUM_TL);
        display_draw_text((int16_t)(x + 6), (int16_t)(y + h - 11),
                          "TURN:TUNE  CLICK:MODE  HOLD:EXIT",
                          DISPLAY_FONT_TINY, UI_MUTED, UI_PANEL,
                          DISPLAY_DATUM_TL);
        return;
    }
    if (sstv) {
        sstv_image(x + 4, y + 4, w - 8, h - 20);
        display_draw_text((int16_t)(x + 6), (int16_t)(y + h - 11),
                          err ? "SSTV  ADC ERROR"
                              : "SSTV  TURN:TUNE  CLICK:MODE  HOLD:EXIT",
                          DISPLAY_FONT_TINY, err ? UI_RED : UI_MUTED,
                          UI_PANEL, DISPLAY_DATUM_TL);
        return;
    }

    /* 여러 줄 CW/RTTY 텍스트: 마지막 6줄을 위에서 아래로 */
    display_draw_text((int16_t)(x + 6), (int16_t)(y + 3), "SIG",
                      DISPLAY_FONT_TINY, UI_MUTED, UI_PANEL,
                      DISPLAY_DATUM_TL);
    bar(x + 28, y + 5, w - 76, 4, decode_level(), 100, UI_OK);
    if (err) {
        display_draw_text((int16_t)(x + w - 6), (int16_t)(y + 3),
                          "ADC ERROR", DISPLAY_FONT_TINY, UI_RED, UI_PANEL,
                          DISPLAY_DATUM_TR);
    }

    const int per = 44;
    const int lines = 6;
    const char *txt = decode_text();
    int len = (int)strlen(txt);
    int start = len > per * lines ? len - per * lines : 0;
    if (len == 0) {
        display_draw_text((int16_t)(x + 8), (int16_t)(y + 16), "WAIT...",
                          DISPLAY_FONT_SMALL, UI_MUTED, UI_PANEL,
                          DISPLAY_DATUM_TL);
    } else {
        for (int i = 0; i < lines && start < len; ++i) {
            int n = len - start;
            if (n > per) {
                n = per;
            }
            char buf[48];
            memcpy(buf, txt + start, (size_t)n);
            buf[n] = '\0';
            display_draw_text((int16_t)(x + 8), (int16_t)(y + 16 + i * 19),
                              buf, DISPLAY_FONT_SMALL, UI_FG, UI_PANEL,
                              DISPLAY_DATUM_TL);
            start += n;
        }
    }

    display_draw_text((int16_t)(x + 6), (int16_t)(y + h - 11),
                      "TURN:TUNE  CLICK:MODE  HOLD:EXIT",
                      DISPLAY_FONT_TINY, UI_MUTED, UI_PANEL,
                      DISPLAY_DATUM_TL);
}

/* ---------------------------------------------------- Decode Settings 화면 */

static int s_dcfg_cur;

void decode_cfg_open(void)
{
    s_dcfg_cur = 0;
    s_hmi = HMI_DECODE_CFG;
    s_nav_ms = now_ms();
    decode_cfg_draw();
}

static void dcfg_switch(int x, int y, bool on)
{
    display_fill_round_rect((int16_t)x, (int16_t)y, 32, 16, 8,
                            on ? UI_OK : UI_TRACK);
    display_fill_round_rect((int16_t)(on ? x + 18 : x + 2), (int16_t)(y + 2),
                            12, 12, 6, on ? UI_FG : UI_MUTED);
}

void decode_cfg_draw(void)
{
    display_fill_screen(UI_BG);
    ui_page_header("Decode Settings", "CW / RTTY / SSTV");

    static const char *const labels[6] = {
        "Input GPIO", "Decode mode", "Auto Wi-Fi Off", "Auto-save files",
        "Save now", "Back"
    };
    char vals[6][16];
    memset(vals, 0, sizeof(vals));
    snprintf(vals[0], sizeof(vals[0]), "GPIO %d", decode_gpio());
    snprintf(vals[1], sizeof(vals[1]), "%s", decode_mode_str());
    snprintf(vals[4], sizeof(vals[4]), "%s", decode_last_saved());

    for (int i = 0; i < 6; ++i) {
        int y = 24 + i * 23;
        bool cur = (i == s_dcfg_cur);
        uint16_t fill = cur ? UI_HSEL : UI_PANEL;
        display_fill_round_rect(6, (int16_t)y, UI_W - 12, 21, 9, fill);
        if (cur) {
            display_draw_round_rect(6, (int16_t)y, UI_W - 12, 21, 9, UI_ACC);
        }
        display_draw_text(18, (int16_t)(y + 4), labels[i], DISPLAY_FONT_SMALL,
                          cur ? UI_ACC_HI : UI_FG, fill, DISPLAY_DATUM_TL);
        if (i == 2 || i == 3) {
            bool on = (i == 2) ? decode_auto_wifi_off() : decode_autosave();
            dcfg_switch(UI_W - 46, y + 2, on);
        } else if (vals[i][0]) {
            char v[20];
            fit_text(v, sizeof(v), vals[i], DISPLAY_FONT_TINY, 120);
            display_draw_text(UI_W - 18, (int16_t)(y + 7), v,
                              DISPLAY_FONT_TINY,
                              cur ? UI_FG : UI_MUTED, fill, DISPLAY_DATUM_TR);
        }
    }

    display_draw_text(UI_W / 2, UI_H - 9,
                      "turn: move   press: change   hold: back",
                      DISPLAY_FONT_TINY, UI_MUTED, UI_BG, DISPLAY_DATUM_TC);
}

void decode_cfg_move(int d)
{
    s_dcfg_cur = (s_dcfg_cur + d + 6) % 6;
    decode_cfg_draw();
}

void decode_cfg_press(void)
{
    switch (s_dcfg_cur) {
    case 0: {
        int target = 11 + ((decode_gpio() - 11 + 1) & 3);
        for (int i = 0; i < 4 && decode_gpio() != target; ++i) {
            decode_cycle_gpio(1);
        }
        break;
    }
    case 1:
        decode_cycle_mode();
        break;
    case 2:
        decode_set_auto_wifi_off(!decode_auto_wifi_off());
        break;
    case 3:
        decode_set_autosave(!decode_autosave());
        break;
    case 4:
        toast(decode_save_now() ? "SAVED /flash/decode"
                                : (decode_last_saved()[0] ? "SAVE FAILED"
                                                          : "NOTHING TO SAVE"));
        break;
    default:
        shell_return();
        return;
    }
    decode_cfg_draw();
}

void ui_draw_decode(const ui_state_t *s)
{
    (void)s;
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
