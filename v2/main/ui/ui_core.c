/*
 * SPDX-License-Identifier: MIT
 *
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * UI core: theme, init, header and shared draw helpers.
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



int ui_mode_slot(radio_mode_t m)
{
    switch (m) {
    case RADIO_MODE_FM:  return 0;
    case RADIO_MODE_AM:  return 1;
    case RADIO_MODE_LSB: return 2;
    default:             return 3;
    }
}


const char *ui_mode_str(radio_mode_t m)
{
    switch (m) {
    case RADIO_MODE_FM:  return "FM";
    case RADIO_MODE_AM:  return "AM";
    case RADIO_MODE_LSB: return "LSB";
    case RADIO_MODE_USB: return "USB";
    }
    return "?";
}

const char *ui_bw_label(const ui_state_t *s)
{
    static const char *fm[]  = {"AUTO", "110K", "84K", "60K", "40K"};
    static const char *am[]  = {"6K", "4K", "3K", "2K", "1K", "1.8K", "2.5K"};
    static const char *ssb[] = {"1.2K", "2.2K", "3K", "4K", "500", "1K"};
    int slot = (s->mode == RADIO_MODE_FM) ? 0
             : (s->mode == RADIO_MODE_AM ? 1 : 2);
    switch (slot) {
    case 0:  return fm[s->bw_code % 5];
    case 1:  return am[s->bw_code % 7];
    default: return ssb[s->bw_code % 6];
    }
}

/* ------------------------------------------------------------- 공통 */

/* UTF-8 문자열에서 n 바이트 앞의 문자 경계(불완전한 꼬리는 버림)를 돌려준다. */
size_t utf8_len_before(const char *s, size_t n)
{
    size_t i = n;
    while (i > 0) {
        unsigned char c = (unsigned char)s[i - 1];
        if ((c & 0x80) == 0) {
            return i;                       /* ASCII 1바이트 */
        }
        size_t j = i;
        while (j > 0 && (((unsigned char)s[j - 1]) & 0xC0) == 0x80) {
            --j;                            /* 연속 바이트의 리드까지 */
        }
        if (j == 0) {
            return 0;
        }
        unsigned char lead = (unsigned char)s[j - 1];
        size_t need = ((lead & 0xE0) == 0xC0) ? 2
                    : ((lead & 0xF0) == 0xE0) ? 3
                    : ((lead & 0xF8) == 0xF0) ? 4 : 1;
        if (i - (j - 1) == need) {
            return i;                       /* 완전한 문자 */
        }
        return j - 1;                       /* 불완전: 리드 바이트 앞에서 자른다 */
    }
    return 0;
}

uint16_t fit_text(char *out, size_t outsz, const char *text,
                         display_font_t font, int maxw)
{
    if (!out || outsz == 0) {
        return 0;
    }
    snprintf(out, outsz, "%s", text ? text : "");
    if (maxw <= 0) {
        out[0] = '\0';
        return 0;
    }
    size_t n = strlen(out);
    while (n > 0 && display_text_width(out, font) > (uint16_t)maxw) {
        /* 바이트가 아니라 UTF-8 문자 경계에서 자른다 */
        n = utf8_len_before(out, n);
        out[n] = '\0';
    }
    return display_text_width(out, font);
}

void panel(int x, int y, int w, int h, int r, uint16_t fill,
                  uint16_t border)
{
    display_fill_round_rect((int16_t)x, (int16_t)y, (uint16_t)w, (uint16_t)h,
                            (uint16_t)r, fill);
    display_draw_round_rect((int16_t)x, (int16_t)y, (uint16_t)w, (uint16_t)h,
                            (uint16_t)r, border);
}

void pill(int x, int y, const char *text, int maxw,
                 uint16_t fg, uint16_t bg)
{
    char buf[24];
    uint16_t tw = fit_text(buf, sizeof(buf), text, DISPLAY_FONT_TINY, maxw - 14);
    uint16_t w = (uint16_t)(tw + 14);
    display_fill_round_rect((int16_t)x, (int16_t)y, w, 14, 7, bg);
    display_draw_text((int16_t)(x + w / 2), (int16_t)(y + 3), buf,
                      DISPLAY_FONT_TINY, fg, bg, DISPLAY_DATUM_TC);
}

static void battery_pill(int x, int y, const battery_state_t *b)
{
    uint16_t col = UI_OK;
    if (b->percent <= 15) {
        col = UI_WARN;
    } else if (b->percent <= 35) {
        col = UI_GOLD;
    }
    panel(x, y, 26, 11, 3, UI_PANEL, UI_MUTED);
    display_fill_rect((int16_t)(x + 26), (int16_t)(y + 3), 2, 5, UI_MUTED);
    int fill = (b->percent * 20) / 100;
    if (fill > 0) {
        display_fill_round_rect((int16_t)(x + 2), (int16_t)(y + 2),
                                (uint16_t)fill, 7, 2, col);
    }
}

void bar(int x, int y, int w, int h, int value, int max_value,
                uint16_t color)
{
    display_fill_round_rect((int16_t)x, (int16_t)y, (uint16_t)w, (uint16_t)h,
                            (uint16_t)(h / 2), UI_TRACK);
    if (max_value <= 0) {
        max_value = 1;
    }
    if (value < 0) {
        value = 0;
    }
    if (value > max_value) {
        value = max_value;
    }
    int fill = (w - 2) * value / max_value;
    if (fill > 0) {
        display_fill_round_rect((int16_t)(x + 1), (int16_t)(y + 1),
                                (uint16_t)fill, (uint16_t)(h - 2),
                                (uint16_t)((h - 2) / 2), color);
    }
}


/* ------------------------------------------------------------- 헤더 */

void wifi_icon(int x, int y, uint16_t color, int bars)
{
    /* 배터리 아이콘 호출 막대: 호출 시마다 개수 변경 */
    static const uint8_t heights[4] = {3, 5, 7, 9};
    if (bars < 0) { bars = 0; }
    if (bars > 4) { bars = 4; }
    for (int i = 0; i < bars; ++i) {
        int h = heights[i];
        display_fill_rect((int16_t)(x + i * 3), (int16_t)(y + 9 - h), 2,
                          (uint16_t)h, color);
    }
}

void draw_status_right(const ui_state_t *s, int right)
{
    if (!s) {
        return;
    }

    char txt[12];
    bool show_icon = false;
    bool show_text = false;
    txt[0] = '\0';

    if (s->have_battery) {
        switch (s->batt_view) {
        case 0:
            show_icon = true;
            break;
        case 1:
            show_text = true;
            snprintf(txt, sizeof(txt), "%u.%02uV",
                     (unsigned)(s->battery.millivolt / 1000),
                     (unsigned)((s->battery.millivolt % 1000) / 10));
            break;
        case 2:
            show_text = true;
            snprintf(txt, sizeof(txt), "%u%%", s->battery.percent);
            break;
        case 4:
            show_text = true;
            show_icon = true;
            snprintf(txt, sizeof(txt), "%u.%02uV",
                     (unsigned)(s->battery.millivolt / 1000),
                     (unsigned)((s->battery.millivolt % 1000) / 10));
            break;
        default:
            show_text = true;
            show_icon = true;
            snprintf(txt, sizeof(txt), "%u%%", s->battery.percent);
            break;
        }
    }

    /* 오른쪽에서 왼쪽으로 배치: 배터리/아이콘/상태/Wi-Fi */
    int cursor = right - 6;
    if (show_icon) {
        display_fill_rect((int16_t)(cursor - 30), 4, 30, 11, UI_BG);
        battery_pill((int16_t)(right - 30), 4, &s->battery);
        cursor = right - 30 - 6;
    }
    if (show_text) {
        int tw = display_text_width(txt, DISPLAY_FONT_TINY);
        int tx = cursor - tw;
        if (tx < 0) {
            tx = 0;
        }
        display_draw_text((int16_t)tx, 7, txt, DISPLAY_FONT_TINY, UI_MUTED,
                          UI_BG, DISPLAY_DATUM_TL);
        cursor = tx - 6;
    }

    if (s->have_battery && s->battery.millivolt > 0 &&
        s->battery.millivolt <= 3700) {
        int tw = display_text_width("LOW", DISPLAY_FONT_TINY);
        int tx = cursor - tw;
        if (tx < 0) {
            tx = 0;
        }
        display_draw_text((int16_t)tx, 7, "LOW", DISPLAY_FONT_TINY, UI_WARN,
                          UI_BG, DISPLAY_DATUM_TL);
        cursor = tx - 6;
    }

    /* Wi-Fi: BLE보다 오른쪽에 배치 */
    if (s->wifi_state == 1) {
        int tw = display_text_width("ap", DISPLAY_FONT_TINY);
        display_draw_text((int16_t)(cursor - tw), 7, "ap", DISPLAY_FONT_TINY,
                          UI_WARN, UI_BG, DISPLAY_DATUM_TL);
        cursor -= tw + 4;
    } else if (s_sta_connected && s->wifi_state == 2) {
        uint16_t wc;
        if (s->wifi_state == 0) {
            wc = UI_MUTED;
        } else if (s->wifi_state == 2) {
            wc = UI_ACC_HI;
        } else {
            wc = UI_GOLD;
        }
        int bars = 0;
        if (s->wifi_state == 1) {
            bars = 4;
        } else if (s->wifi_state == 2) {
            int r = s->wifi_rssi;
            bars = (r >= -55) ? 4 : (r >= -65) ? 3 : (r >= -75) ? 2 : 1;
        }
        const char *lbl = (s->wifi_state == 0) ? NULL
                        : (s->wifi_state == 1) ? "ap" : "sta";
        int lw = lbl ? display_text_width(lbl, DISPLAY_FONT_TINY) : 0;
        int gx = cursor - (12 + (lbl ? 3 + lw : 0));
        if (gx < 0) {
            gx = 0;
        }
        wifi_icon(gx, 4, wc, bars);
        if (lbl) {
            display_draw_text((int16_t)(gx + 15), 7, lbl, DISPLAY_FONT_TINY,
                              UI_MUTED, UI_BG, DISPLAY_DATUM_TL);
        }
        cursor = gx - 6;
    }

    /* BLE: 메뉴 타일과 같은 대칭 블루투스 룬. 끊김=빨강, 연결=초록 */
    if (s_ble_on) {
        uint16_t bc = (s_ble_state == 2) ? UI_OK : UI_RED;
        int bx = cursor - 9;
        if (bx >= 0) {
            bt_rune(bx, 11, bc);
        }
    }
}

/* 9x11 상태바 룬 — 메뉴 타일과 같은 외곽선을 픽셀 단위로 다시 찍은 것
   (24x24 원본은 tools/gen-bt-icon.py 가 같은 폴리곤에서 뽑는다) */
static const char *const BT_RUNE[11] = {
    "....#....",
    "....##...",
    ".##.###..",
    "..######.",
    "...####..",
    "....##...",
    "...####..",
    "..######.",
    ".##.###..",
    "....##...",
    "....#....",
};

void bt_rune(int x, int y, uint16_t col)
{
    const int top = y - 5;
    for (int r = 0; r < 11; ++r) {
        const char *row = BT_RUNE[r];
        for (int c = 0; c < 9; ++c) {
            if (row[c] == '#') {
                display_fill_rect((int16_t)(x + c), (int16_t)(top + r), 1, 1,
                                  col);
            }
        }
    }
}

void draw_header_tabs(ui_tab_t tab, const ui_state_t *s)
{
    (void)tab;
    display_fill_rect(0, 0, UI_W, HDR_H, UI_BG);

    if (s) {
        if (s_power_save) {
            display_fill_round_rect(4, 4, 7, 9, 3, UI_OK);
            display_draw_line(4, 12, 10, 5, UI_BG);
        } else {
            display_fill_round_rect(5, 4, 2, 9, 1, UI_ACC);
        }
        if (s->clock[0]) {
            display_draw_text(12, 6, s->clock, DISPLAY_FONT_TINY, UI_FG,
                              UI_BG, DISPLAY_DATUM_TL);
        }
        if (s->save_active) {
            display_draw_text(50, 7, "SAVE", DISPLAY_FONT_TINY, UI_ACC_HI,
                              UI_BG, DISPLAY_DATUM_TL);
        }
        draw_status_right(s, UI_W);
    }
    display_fill_rect(0, HDR_LINE_Y, UI_W, 1, UI_LINE);
}

void draw_header_msg(const ui_state_t *s)
{
    const char *msg = NULL;
    uint16_t col = UI_MUTED;
    char seek_buf[20];
    if (!s->radio_ok) {
        msg = "ERR";
        col = UI_WARN;
    } else if (s->seeking) {
        int pct = 0;
        if (s->sw_max > 0) {
            pct = (s->sw_steps * 100) / s->sw_max;
            if (pct > 100) { pct = 100; }
        }
        snprintf(seek_buf, sizeof(seek_buf), "SEEK%d%%", pct);
        msg = seek_buf;
        col = UI_ACC;
    } else if (s->seek_mode) {
        msg = "SEEK";
        col = UI_MUTED;
    } else if (s->patch_missing) {
        msg = "SSB";
        col = UI_WARN;
    }
    if (s->save_active) {
        display_fill_rect(74, 1, 96, HDR_H - 2, UI_BG);
        if (msg) {
            display_draw_text(78, 5, msg, DISPLAY_FONT_TINY, col, UI_BG,
                              DISPLAY_DATUM_TL);
        }
    } else {
        display_fill_rect(46, 1, 124, HDR_H - 2, UI_BG);
        if (msg) {
            display_draw_text(48, 5, msg, DISPLAY_FONT_TINY, col, UI_BG,
                              DISPLAY_DATUM_TL);
        }
    }
}

/* ------------------------------------------------------------- RADIO */

uint16_t ui_pal[UI_P_COUNT];

/* 8비트 색을 패널의 5-6-5 팔레트로 */
#define C8(r, g, b) UI_RGB(((r) >> 3), ((g) >> 2), ((b) >> 3))

static void theme_set_basic(uint16_t bg, uint16_t panel, uint16_t hl,
                            uint16_t hsel, uint16_t cell, uint16_t line,
                            uint16_t track, uint16_t fg, uint16_t muted,
                            uint16_t acc, uint16_t acc_hi, uint16_t gold,
                            uint16_t ok, uint16_t warn, uint16_t red,
                            uint16_t blue)
{
    ui_pal[UI_P_BG]     = bg;
    ui_pal[UI_P_PANEL]  = panel;
    ui_pal[UI_P_HL]     = hl;
    ui_pal[UI_P_HSEL]   = hsel;
    ui_pal[UI_P_CELL]   = cell;
    ui_pal[UI_P_LINE]   = line;
    ui_pal[UI_P_TRACK]  = track;
    ui_pal[UI_P_FG]     = fg;
    ui_pal[UI_P_MUTED]  = muted;
    ui_pal[UI_P_ACC]    = acc;
    ui_pal[UI_P_ACC_HI] = acc_hi;
    ui_pal[UI_P_GOLD]   = gold;
    ui_pal[UI_P_OK]     = ok;
    ui_pal[UI_P_WARN]   = warn;
    ui_pal[UI_P_RED]    = red;
    ui_pal[UI_P_BLUE]   = blue;
}

void ui_theme_set(int theme)
{
    switch (theme < 0 || theme > 9 ? 0 : theme) {
    case 1:  /* BLACK: true black + white, no colour */
        theme_set_basic(C8(0, 0, 0), C8(10, 10, 10), C8(26, 26, 28),
                        C8(38, 38, 40), C8(16, 16, 16), C8(78, 78, 80),
                        C8(44, 44, 46), C8(255, 255, 255), C8(150, 150, 155),
                        C8(255, 255, 255), C8(255, 255, 255), C8(255, 255, 255),
                        C8(235, 235, 235), C8(200, 200, 200), C8(255, 255, 255),
                        C8(255, 255, 255));
        break;
    case 2:  /* WHITE: true white + black, no colour */
        theme_set_basic(C8(255, 255, 255), C8(245, 245, 245), C8(226, 226, 226),
                        C8(214, 228, 255), C8(238, 238, 238), C8(160, 160, 160),
                        C8(204, 204, 204), C8(0, 0, 0), C8(104, 104, 104),
                        C8(0, 0, 0), C8(0, 0, 0), C8(120, 120, 120),
                        C8(60, 60, 60), C8(90, 90, 90), C8(0, 0, 0),
                        C8(0, 0, 0));
        break;
    case 4:  /* DARK: soft black cards, blue accent */
        theme_set_basic(C8(0, 0, 0), C8(28, 28, 30), C8(46, 46, 50),
                        C8(12, 40, 66), C8(44, 44, 46), C8(88, 88, 92),
                        C8(72, 72, 76), C8(255, 255, 255), C8(150, 150, 155),
                        C8(10, 132, 255), C8(100, 210, 255), C8(255, 214, 10),
                        C8(48, 209, 88), C8(255, 159, 10), C8(255, 69, 58),
                        C8(10, 132, 255));
        break;
    case 5:  /* GREEN: green phosphor */
        theme_set_basic(C8(0, 0, 0), C8(0, 14, 4), C8(0, 26, 10),
                        C8(0, 34, 14), C8(0, 18, 6), C8(34, 92, 52),
                        C8(0, 58, 24), C8(180, 255, 180), C8(70, 178, 90),
                        C8(60, 255, 120), C8(140, 255, 170), C8(200, 255, 120),
                        C8(90, 255, 130), C8(230, 200, 60), C8(255, 90, 60),
                        C8(90, 255, 130));
        break;
    case 7:  /* BLUE: deep navy surface, cyan accent */
        theme_set_basic(C8(6, 12, 26), C8(16, 28, 52), C8(30, 50, 88),
                        C8(20, 70, 120), C8(22, 38, 68), C8(70, 96, 136),
                        C8(54, 78, 116), C8(235, 244, 255), C8(140, 168, 206),
                        C8(64, 196, 255), C8(150, 226, 255), C8(255, 200, 70),
                        C8(70, 220, 160), C8(255, 176, 60), C8(255, 96, 90),
                        C8(64, 196, 255));
        break;
    case 8:  /* AMBER: warm charcoal, amber accent */
        theme_set_basic(C8(20, 16, 10), C8(38, 30, 20), C8(60, 48, 32),
                        C8(80, 56, 16), C8(46, 36, 22), C8(104, 90, 70),
                        C8(92, 76, 52), C8(255, 240, 214), C8(184, 162, 132),
                        C8(255, 176, 40), C8(255, 214, 120), C8(255, 210, 90),
                        C8(140, 220, 120), C8(255, 160, 50), C8(255, 90, 70),
                        C8(255, 176, 40));
        break;
    case 9:  /* CORAL: slate surface, coral accent */
        theme_set_basic(C8(18, 20, 24), C8(32, 36, 42), C8(50, 56, 64),
                        C8(74, 44, 48), C8(40, 44, 50), C8(92, 100, 112),
                        C8(80, 88, 100), C8(255, 244, 240), C8(176, 172, 176),
                        C8(255, 112, 96), C8(255, 168, 150), C8(255, 196, 90),
                        C8(110, 214, 160), C8(255, 168, 90), C8(255, 90, 90),
                        C8(120, 178, 255));
        break;
    case 3:  /* LIGHT (explicit) */
    default: /* OFF / default: light surface, white cards, blue accent */
        theme_set_basic(C8(242, 242, 247), C8(255, 255, 255), C8(222, 222, 227),
                        C8(224, 239, 255), C8(239, 239, 244), C8(168, 168, 174),
                        C8(208, 208, 214), C8(0, 0, 0), C8(106, 106, 112),
                        C8(10, 132, 255), C8(0, 110, 230), C8(255, 149, 0),
                        C8(52, 199, 89), C8(255, 149, 0), C8(255, 59, 48),
                        C8(10, 132, 255));
        break;
    }
}

void ui_init(void)
{
    ui_theme_set(s_theme);
    display_fill_screen(UI_BG);
    display_flush();
}

/* v2 공용 페이지 헤더: 16px 제목 + 오른쪽 작은 보조 텍스트 */
void ui_page_header(const char *title, const char *right)
{
    display_fill_rect(0, 0, UI_W, 20, UI_BG);
    display_draw_text(10, 2, title, DISPLAY_FONT_SMALL, UI_FG, UI_BG,
                      DISPLAY_DATUM_TL);
    if (right && right[0]) {
        display_draw_text(UI_W - 10, 6, right, DISPLAY_FONT_TINY, UI_MUTED,
                          UI_BG, DISPLAY_DATUM_TR);
    }
}

void ui_draw_header(const ui_state_t *s)
{
    if (ui_custom_active()) {
        return;
    }
    draw_header_tabs(UI_TAB_RADIO, s);
    draw_header_msg(s);
}

void ui_fmt_freq(const ui_state_t *s, char *num, size_t n,
                     const char **unit)
{
    if (s->mode == RADIO_MODE_FM) {
        /* FM은 MHz 단위로 소수점 두 자리 표시 */
        snprintf(num, n, "%lu.%02lu",
                 (unsigned long)(s->freq_hz / 1000000),
                 (unsigned long)((s->freq_hz / 10000) % 100));
        *unit = "MHz";
    } else if (s->unit_mode == 1) {
        if (band_is_ssb(s->mode)) {
            snprintf(num, n, "%lu.%02lu",
                     (unsigned long)(s->freq_hz / 1000),
                     (unsigned long)((s->freq_hz % 1000) / 10));
        } else {
            snprintf(num, n, "%lu", (unsigned long)(s->freq_hz / 1000));
        }
        *unit = "kHz";
    } else {
        if (band_is_ssb(s->mode)) {
            snprintf(num, n, "%lu.%05lu",
                     (unsigned long)(s->freq_hz / 1000000),
                     (unsigned long)((s->freq_hz / 10) % 100000));
        } else {
            snprintf(num, n, "%lu.%03lu",
                     (unsigned long)(s->freq_hz / 1000000),
                     (unsigned long)((s->freq_hz / 1000) % 1000));
        }
        *unit = "MHz";
    }
}




/* --------------------------------------------------- 좌우 분할 (가운데 70%) */


void ui_fmt_step(const ui_state_t *s, char *buf, size_t n)
{
    if (s->step_hz <= 0) {
        snprintf(buf, n, "BAND");
    } else if (s->step_hz == 10) {
        snprintf(buf, n, "0.01K");
    } else if (s->step_hz == 100) {
        snprintf(buf, n, "0.1K");
    } else if (s->step_hz % 1000 == 0) {
        snprintf(buf, n, "%dK", s->step_hz / 1000);
    } else {
        snprintf(buf, n, "%dH", s->step_hz);
    }
}
