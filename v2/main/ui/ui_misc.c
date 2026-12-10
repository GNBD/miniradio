/*
 * SPDX-License-Identifier: MIT
 *
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * Time set, EiBi views, splash, confirm and about.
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
#include "lang.h"
#include "ui_int.h"
#include "app.h"

extern char s_reset_reason[16];
#include "hmi.h"
#include "flashfs.h"
#include "esp_heap_caps.h"
/* ------------------------------------------------------------- 시간 설정 */

void ui_draw_time_set(int year, int month, int day, int hour, int minute,
                      int field, int utc_min)
{
    display_fill_screen(UI_BG);

    char buf[16];
    snprintf(buf, sizeof(buf), "UTC%+d", utc_min / 60);
    ui_page_header("Date & time", buf);

    panel(16, 36, 288, 74, 18, UI_PANEL, UI_LINE);

    /* 날짜: YYYY-MM-DD */
    int x = 120;
    int y = 46;
    snprintf(buf, sizeof(buf), "%04d", year);
    display_draw_text((int16_t)x, (int16_t)y, buf, DISPLAY_FONT_SMALL,
                      field == 0 ? UI_ACC_HI : UI_FG, UI_PANEL,
                      DISPLAY_DATUM_TL);
    x += 32;
    display_draw_text((int16_t)x, (int16_t)y, "-", DISPLAY_FONT_SMALL, UI_MUTED,
                      UI_PANEL, DISPLAY_DATUM_TL);
    x += 8;
    snprintf(buf, sizeof(buf), "%02d", month);
    display_draw_text((int16_t)x, (int16_t)y, buf, DISPLAY_FONT_SMALL,
                      field == 1 ? UI_ACC_HI : UI_FG, UI_PANEL,
                      DISPLAY_DATUM_TL);
    x += 16;
    display_draw_text((int16_t)x, (int16_t)y, "-", DISPLAY_FONT_SMALL, UI_MUTED,
                      UI_PANEL, DISPLAY_DATUM_TL);
    x += 8;
    snprintf(buf, sizeof(buf), "%02d", day);
    display_draw_text((int16_t)x, (int16_t)y, buf, DISPLAY_FONT_SMALL,
                      field == 2 ? UI_ACC_HI : UI_FG, UI_PANEL,
                      DISPLAY_DATUM_TL);

    /* 시간: HH:MM */
    int hw = display_text_width("00", DISPLAY_FONT_LARGE);
    int cw = display_text_width(":", DISPLAY_FONT_LARGE);
    int total = hw * 2 + cw;
    x = UI_W / 2 - total / 2;
    y = 66;
    snprintf(buf, sizeof(buf), "%02d", hour);
    display_draw_text((int16_t)x, (int16_t)y, buf, DISPLAY_FONT_LARGE,
                      field == 3 ? UI_ACC_HI : UI_FG, UI_PANEL,
                      DISPLAY_DATUM_TL);
    x += hw;
    display_draw_text((int16_t)x, (int16_t)y, ":", DISPLAY_FONT_LARGE, UI_MUTED,
                      UI_PANEL, DISPLAY_DATUM_TL);
    x += cw;
    snprintf(buf, sizeof(buf), "%02d", minute);
    display_draw_text((int16_t)x, (int16_t)y, buf, DISPLAY_FONT_LARGE,
                      field == 4 ? UI_ACC_HI : UI_FG, UI_PANEL,
                      DISPLAY_DATUM_TL);

    static const char *const names[5] = {"YEAR", "MONTH", "DAY", "HOUR",
                                         "MINUTE"};
    display_draw_text(UI_W / 2, 118, names[field], DISPLAY_FONT_SMALL, UI_FG,
                      UI_BG, DISPLAY_DATUM_TC);
    display_draw_text(UI_W / 2, 136, "turn: adjust   press: next",
                      DISPLAY_FONT_TINY, UI_MUTED, UI_BG, DISPLAY_DATUM_TC);
    display_draw_text(UI_W / 2, 150, "hold: save", DISPLAY_FONT_TINY,
                      UI_MUTED, UI_BG, DISPLAY_DATUM_TC);
}

/* ------------------------------------------------------------- EiBi UI */

void ui_draw_eibi_app(int cursor, bool ready, int entries)
{
    display_fill_screen(UI_BG);

    display_fill_round_rect(8, 5, 3, 12, 1, UI_ACC);
    display_draw_text(16, 7, "EIBI SCHEDULE", DISPLAY_FONT_TINY, UI_FG, UI_BG,
                      DISPLAY_DATUM_TL);

    panel(6, 22, 308, 40, 12, UI_PANEL, UI_LINE);
    char buf[48];
    if (ready) {
        snprintf(buf, sizeof(buf), "STORED  %d entries", entries);
        display_draw_text(16, 30, buf, DISPLAY_FONT_SMALL, UI_OK, UI_PANEL,
                          DISPLAY_DATUM_TL);
    } else {
        display_draw_text(16, 30, "NO SCHEDULE", DISPLAY_FONT_SMALL, UI_MUTED,
                          UI_PANEL, DISPLAY_DATUM_TL);
    }
    display_draw_text(16, 48, "shortwave broadcast schedule", DISPLAY_FONT_TINY,
                      UI_MUTED, UI_PANEL, DISPLAY_DATUM_TL);

    static const char *const items[2] = {"DOWNLOAD", "VIEW ALL"};
    static const char *const hints[2] = {"internet", "browse"};
    for (int i = 0; i < 2; ++i) {
        int y = 72 + i * 30;
        bool cur = (i == cursor);
        if (cur) {
            display_fill_round_rect(10, (int16_t)y, 300, 23, 10, UI_HSEL);
            display_fill_round_rect(15, (int16_t)(y + 7), 3, 10, 1, UI_ACC);
        }
        display_draw_text(28, (int16_t)(y + 4), items[i], DISPLAY_FONT_SMALL,
                          cur ? UI_FG : UI_MUTED, cur ? UI_HSEL : UI_BG,
                          DISPLAY_DATUM_TL);
        display_draw_text(300, (int16_t)(y + 6), hints[i], DISPLAY_FONT_TINY,
                          UI_ACC_HI, cur ? UI_HSEL : UI_BG,
                          DISPLAY_DATUM_TR);
    }

    display_draw_text(10, UI_H - 10, "turn: select   press: ok   hold: back",
                      DISPLAY_FONT_TINY, UI_MUTED, UI_BG, DISPLAY_DATUM_TL);
}

#define EIBI_VIEW_ROWS 5
#define EIBI_VIEW_RH   24

static char s_eb_ub[16];
static char s_eb_lb[16];

/* 하단 시계: UTC / LOCAL (분이 바뀔 때만 다시 그림) */
void ui_draw_eibi_clock(void)
{
    char ub[16];
    char lb[16];
    if (s_clock_set) {
        int64_t utc = clock_utc_now();
        int64_t rem = utc % 86400;
        if (rem < 0) {
            rem += 86400;
        }
        snprintf(ub, sizeof(ub), "UTC %02d:%02d",
                 (int)(rem / 3600), (int)((rem / 60) % 60));
        int y, mo, d, h, mi;
        local_datetime(&y, &mo, &d, &h, &mi);
        snprintf(lb, sizeof(lb), "LOCAL %02d:%02d", h, mi);
    } else {
        snprintf(ub, sizeof(ub), "UTC --:--");
        snprintf(lb, sizeof(lb), "LOCAL --:--");
    }
    if (strcmp(ub, s_eb_ub) == 0 && strcmp(lb, s_eb_lb) == 0) {
        return;
    }
    memcpy(s_eb_ub, ub, sizeof(s_eb_ub));
    memcpy(s_eb_lb, lb, sizeof(s_eb_lb));

    display_fill_rect(0, 146, UI_W, 1, UI_LINE);
    display_draw_text(8, 150, lb, DISPLAY_FONT_TINY, UI_ACC_HI, UI_BG,
                      DISPLAY_DATUM_TL);
    display_draw_text(UI_W - 8, 150, ub, DISPLAY_FONT_TINY, UI_MUTED, UI_BG,
                      DISPLAY_DATUM_TR);
}

void ui_draw_eibi_view(int cursor, int top, int total)
{
    display_fill_screen(UI_BG);
    s_eb_ub[0] = '\0';
    s_eb_lb[0] = '\0';

    display_fill_round_rect(8, 5, 3, 12, 1, UI_ACC);
    display_draw_text(16, 7, "EIBI SCHEDULE", DISPLAY_FONT_TINY, UI_FG, UI_BG,
                      DISPLAY_DATUM_TL);
    char hb[24];
    snprintf(hb, sizeof(hb), "%d/%d", total > 0 ? cursor + 1 : 0, total);
    display_draw_text(UI_W - 8, 7, hb, DISPLAY_FONT_TINY, UI_ACC_HI, UI_BG,
                      DISPLAY_DATUM_TR);
    display_fill_rect(0, HDR_LINE_Y, UI_W, 1, UI_LINE);

    for (int i = 0; i < EIBI_VIEW_ROWS; ++i) {
        int idx = top + i;
        if (idx >= total) {
            break;
        }
        eibi_rec_t rec;
        if (!eibi_read_record(idx, &rec)) {
            break;
        }
        int y = 24 + i * EIBI_VIEW_RH;
        bool cur = (idx == cursor);
        if (cur) {
            display_fill_round_rect(6, (int16_t)y, UI_W - 12, 22, 8, UI_HSEL);
            display_fill_round_rect(10, (int16_t)(y + 7), 2, 10, 1, UI_ACC);
        }
        char fb[20];
        snprintf(fb, sizeof(fb), "%u kHz", (unsigned)rec.freq);
        display_draw_text(16, (int16_t)(y + 1), fb, DISPLAY_FONT_TINY,
                          cur ? UI_FG : UI_OK, cur ? UI_HSEL : UI_BG,
                          DISPLAY_DATUM_TL);
        char tb[24];
        snprintf(tb, sizeof(tb), "%02u:%02u-%02u:%02u",
                 rec.sh, rec.sm, rec.eh, rec.em);
        display_draw_text(UI_W - 12, (int16_t)(y + 1), tb, DISPLAY_FONT_TINY,
                          cur ? UI_ACC_HI : UI_MUTED, cur ? UI_HSEL : UI_BG,
                          DISPLAY_DATUM_TR);
        char nb[40];
        fit_text(nb, sizeof(nb), rec.name, DISPLAY_FONT_TINY, UI_W - 30);
        display_draw_text(16, (int16_t)(y + 11), nb, DISPLAY_FONT_TINY,
                          cur ? UI_FG : UI_MUTED, cur ? UI_HSEL : UI_BG,
                          DISPLAY_DATUM_TL);
    }

    if (total > EIBI_VIEW_ROWS) {
        int h = EIBI_VIEW_ROWS * EIBI_VIEW_RH;
        int thumb_h = h * EIBI_VIEW_ROWS / total;
        if (thumb_h < 12) {
            thumb_h = 12;
        }
        int span = total - EIBI_VIEW_ROWS;
        int thumb_y = 24 + (h - thumb_h) * top / (span > 0 ? span : 1);
        display_fill_rect(UI_W - 3, 24, 2, (uint16_t)h, UI_TRACK);
        display_fill_rect(UI_W - 3, (int16_t)thumb_y, 2, (uint16_t)thumb_h,
                          UI_MUTED);
    }

    ui_draw_eibi_clock();

    display_draw_text(8, UI_H - 8, "turn: page   press: back",
                      DISPLAY_FONT_TINY, UI_MUTED, UI_BG, DISPLAY_DATUM_TL);
}

void ui_draw_splash_app(int cursor, bool on, int mode, const char *callsign,
                        const char *welcome)
{
    display_fill_screen(UI_BG);
    ui_page_header("Splash", "power-on screen");

    const char *labels[4] = {"Splash", "Mode", "Callsign", "Welcome"};
    char v0[8];
    snprintf(v0, sizeof(v0), "%s", on ? "ON" : "OFF");
    const char *values[4];
    values[0] = v0;
    values[1] = (mode == 1) ? "WELCOME" : "CALLSIGN";
    values[2] = (callsign && callsign[0]) ? callsign : "not set";
    values[3] = (welcome && welcome[0]) ? welcome : "not set";

    for (int i = 0; i < 4; ++i) {
        int y = 24 + i * 33;
        bool cur = (i == cursor);
        uint16_t fill = cur ? UI_HSEL : UI_PANEL;
        display_fill_round_rect(6, (int16_t)y, UI_W - 12, 30, 12, fill);
        if (cur) {
            display_draw_round_rect(6, (int16_t)y, UI_W - 12, 30, 12, UI_ACC);
        }
        display_draw_text(20, (int16_t)(y + 6), labels[i],
                          DISPLAY_FONT_SMALL, cur ? UI_ACC_HI : UI_FG, fill,
                          DISPLAY_DATUM_TL);
        char vb[48];
        fit_text(vb, sizeof(vb), values[i], DISPLAY_FONT_SMALL, 150);
        display_draw_text(UI_W - 20, (int16_t)(y + 6), vb,
                          DISPLAY_FONT_SMALL, cur ? UI_FG : UI_MUTED, fill,
                          DISPLAY_DATUM_TR);
    }

    display_draw_text(UI_W / 2, UI_H - 9,
                      "turn: select   press: ok   hold: back",
                      DISPLAY_FONT_TINY, UI_MUTED, UI_BG, DISPLAY_DATUM_TC);
}

void ui_draw_eibi_dl(int entries, int bytes, int dots)
{
    display_fill_screen(UI_BG);
    display_fill_round_rect(8, 5, 3, 12, 1, UI_ACC);
    display_draw_text(16, 7, "EIBI DOWNLOAD", DISPLAY_FONT_TINY, UI_FG, UI_BG,
                      DISPLAY_DATUM_TL);

    panel(6, 42, 308, 84, 18, UI_PANEL, UI_LINE);
    display_draw_text(UI_W / 2, 54, "DOWNLOADING", DISPLAY_FONT_LARGE, UI_FG,
                      UI_PANEL, DISPLAY_DATUM_TC);

    for (int i = 0; i < 3; ++i) {
        int on = (dots % 4) > i;
        display_fill_round_rect((int16_t)(144 + i * 14), 88, 6, 6, 3,
                                on ? UI_ACC_HI : UI_LINE);
    }

    char buf[48];
    snprintf(buf, sizeof(buf), "%d entries  %d KB", entries, bytes / 1024);
    display_draw_text(UI_W / 2, 104, buf, DISPLAY_FONT_TINY, UI_MUTED, UI_PANEL,
                      DISPLAY_DATUM_TC);

    display_draw_text(UI_W / 2, 144, "from eibispace.de", DISPLAY_FONT_TINY,
                      UI_MUTED, UI_BG, DISPLAY_DATUM_TC);
}

void ui_draw_confirm(const char *title, const char *msg, bool yes)
{
    display_fill_screen(UI_BG);
    panel(30, 44, 260, 86, 18, UI_PANEL, UI_LINE);

    display_draw_text(UI_W / 2, 56, title ? title : "CONFIRM",
                      DISPLAY_FONT_SMALL, UI_FG, UI_PANEL, DISPLAY_DATUM_TC);

    char buf[80];
    fit_text(buf, sizeof(buf), msg ? msg : "", DISPLAY_FONT_TINY, 230);
    display_draw_text(UI_W / 2, 76, buf, DISPLAY_FONT_TINY, UI_MUTED, UI_PANEL,
                      DISPLAY_DATUM_TC);

    static const char *const opts[2] = {"NO", "YES"};
    for (int i = 0; i < 2; ++i) {
        int x = 48 + i * 120;
        bool cur = (yes == (i == 1));
        display_fill_round_rect((int16_t)x, 96, 104, 22, 10,
                                cur ? UI_ACC : UI_CELL);
        if (!cur) {
            display_draw_round_rect((int16_t)x, 96, 104, 22, 10, UI_LINE);
        }
        display_draw_text((int16_t)(x + 52), 102, opts[i], DISPLAY_FONT_SMALL,
                          cur ? 0xFFFF : UI_FG, cur ? UI_ACC : UI_CELL,
                          DISPLAY_DATUM_TC);
    }

    display_draw_text(UI_W / 2, UI_H - 12,
                      "turn: select   press: ok   hold: back",
                      DISPLAY_FONT_TINY, UI_MUTED, UI_BG, DISPLAY_DATUM_TC);
}

void ui_draw_choice(const char *title, const char *sub,
                    const char *const *opts, int count, int cur)
{
    if (count < 1) {
        return;
    }
    if (count > 4) {
        count = 4;
    }
    display_fill_screen(UI_BG);

    int h = 44 + count * 26;
    int y0 = (UI_H - h) / 2 - 6;
    panel(30, y0, 260, h, 18, UI_PANEL, UI_LINE);

    /* 제목(16px) 아래에 부제(8px)를 둔다. 예전에는 부제가 제목 칸에
       겹쳤고, 선택지 글자가 알약(22px) 아래로 넘쳐 있었다. */
    display_draw_text(UI_W / 2, (int16_t)(y0 + 8), title ? title : "",
                      DISPLAY_FONT_SMALL, UI_FG, UI_PANEL, DISPLAY_DATUM_TC);
    if (sub && sub[0]) {
        char buf[64];
        fit_text(buf, sizeof(buf), sub, DISPLAY_FONT_TINY, 234);
        display_draw_text(UI_W / 2, (int16_t)(y0 + 26), buf, DISPLAY_FONT_TINY,
                          UI_MUTED, UI_PANEL, DISPLAY_DATUM_TC);
    }

    for (int i = 0; i < count; ++i) {
        int y = y0 + 38 + i * 26;
        bool on = (i == cur);
        display_fill_round_rect(44, (int16_t)y, 232, 22, 10,
                                on ? UI_ACC : UI_CELL);
        if (!on) {
            display_draw_round_rect(44, (int16_t)y, 232, 22, 10, UI_LINE);
        }
        /* 알약 높이 22px - 글자 16px → 위에서 3px 들어간 중앙 */
        display_draw_text(UI_W / 2, (int16_t)(y + 3), tr(opts[i]),
                          DISPLAY_FONT_SMALL, on ? 0xFFFF : UI_FG,
                          on ? UI_ACC : UI_CELL, DISPLAY_DATUM_TC);
    }

    display_draw_text(UI_W / 2, UI_H - 12,
                      "turn: select   press: ok   hold: back",
                      DISPLAY_FONT_TINY, UI_MUTED, UI_BG, DISPLAY_DATUM_TC);
}

void ui_draw_about(const char *version, const char *idf, const char *build,
                   int page)
{
    display_fill_screen(UI_BG);

    const char *title = (page == 0) ? "GitHub"
                       : (page == 1) ? "About"
                       : (page == 2) ? "Licenses" : "Status";
    char pg[16];
    snprintf(pg, sizeof(pg), "%d/4", page + 1);
    ui_page_header(title, pg);

    panel(6, 24, 308, 128, 14, UI_PANEL, UI_LINE);

    if (page == 0) {
        static const char *const url = "https://gnbdatsmini.netlify.app/";
        display_fill_round_rect(10, 28, 124, 124, 10, 0xFFFF);
        if (display_draw_qr(url, 28, 46, 3, 0x0000, 0xFFFF) != ESP_OK) {
            display_draw_text(72, 80, "QR ERR", DISPLAY_FONT_SMALL,
                              UI_RED, 0xFFFF, DISPLAY_DATUM_TC);
        }

        display_draw_text(142, 34, "GITHUB", DISPLAY_FONT_TINY, UI_ACC_HI,
                          UI_PANEL, DISPLAY_DATUM_TL);
        display_draw_text(142, 50, "GNBD miniradio", DISPLAY_FONT_TINY,
                          UI_FG, UI_PANEL, DISPLAY_DATUM_TL);
        display_draw_text(142, 68, "gnbdatsmini", DISPLAY_FONT_TINY,
                          UI_ACC, UI_PANEL, DISPLAY_DATUM_TL);
        display_draw_text(142, 80, "netlify.app", DISPLAY_FONT_TINY,
                          UI_ACC, UI_PANEL, DISPLAY_DATUM_TL);
        display_draw_text(142, 102, "SCAN TO OPEN", DISPLAY_FONT_TINY,
                          UI_MUTED, UI_PANEL, DISPLAY_DATUM_TL);

        display_draw_text(UI_W / 2, UI_H - 10,
                          "turn: pages   press: back", DISPLAY_FONT_TINY,
                          UI_MUTED, UI_BG, DISPLAY_DATUM_TC);
    } else if (page == 1) {
        display_draw_text(UI_W / 2, 64, "MINI-RADIO FIRMWARE",
                          DISPLAY_FONT_TINY, UI_ACC_HI, UI_PANEL,
                          DISPLAY_DATUM_TC);
        display_fill_rect(64, 78, 192, 1, UI_LINE);

        char buf[64];
        char val[64];
        display_draw_text(24, 82, "VERSION", DISPLAY_FONT_TINY, UI_MUTED,
                          UI_PANEL, DISPLAY_DATUM_TL);
        display_draw_text(296, 82, version ? version : "-", DISPLAY_FONT_TINY,
                          UI_FG, UI_PANEL, DISPLAY_DATUM_TR);

        display_draw_text(24, 94, "BUILD", DISPLAY_FONT_TINY, UI_MUTED,
                          UI_PANEL, DISPLAY_DATUM_TL);
        display_draw_text(296, 94, build ? build : "-", DISPLAY_FONT_TINY,
                          UI_FG, UI_PANEL, DISPLAY_DATUM_TR);

        display_draw_text(24, 106, "ESP-IDF", DISPLAY_FONT_TINY, UI_MUTED,
                          UI_PANEL, DISPLAY_DATUM_TL);
        snprintf(buf, sizeof(buf), "%s", idf ? idf : "-");
        fit_text(val, sizeof(val), buf, DISPLAY_FONT_TINY, 200);
        display_draw_text(296, 106, val, DISPLAY_FONT_TINY, UI_FG, UI_PANEL,
                          DISPLAY_DATUM_TR);

        display_draw_text(24, 118, "CHIP", DISPLAY_FONT_TINY, UI_MUTED,
                          UI_PANEL, DISPLAY_DATUM_TL);
        display_draw_text(296, 118, "ESP32-S3 + SI4732", DISPLAY_FONT_TINY,
                          UI_FG, UI_PANEL, DISPLAY_DATUM_TR);

        display_draw_text(24, 130, "SSB PATCH", DISPLAY_FONT_TINY, UI_MUTED,
                          UI_PANEL, DISPLAY_DATUM_TL);
        display_draw_text(296, 130, "PU2CLR / Silicon Labs", DISPLAY_FONT_TINY,
                          UI_FG, UI_PANEL, DISPLAY_DATUM_TR);

        display_draw_text(24, 142, "RESET", DISPLAY_FONT_TINY, UI_MUTED,
                          UI_PANEL, DISPLAY_DATUM_TL);
        display_draw_text(296, 142, s_reset_reason, DISPLAY_FONT_TINY,
                          strcmp(s_reset_reason, "POWERON") &&
                          strcmp(s_reset_reason, "SOFTWARE") ? UI_RED : UI_FG,
                          UI_PANEL, DISPLAY_DATUM_TR);

        display_draw_text(UI_W / 2, UI_H - 10,
                          "turn: pages   press: back", DISPLAY_FONT_TINY,
                          UI_MUTED, UI_BG, DISPLAY_DATUM_TC);
    } else if (page == 3) {
        char buf[64];
        char val[64];
        char row[80];
        size_t tot = 0, used = 0;
        flashfs_info(&tot, &used);
        uint32_t up = now_ms() / 1000u;

        display_draw_text(24, 32, "LIVE", DISPLAY_FONT_TINY, UI_ACC_HI,
                          UI_PANEL, DISPLAY_DATUM_TL);
        display_draw_text(UI_W - 24, 32, "1 s refresh", DISPLAY_FONT_TINY,
                          UI_MUTED, UI_PANEL, DISPLAY_DATUM_TR);
        display_fill_rect(24, 44, UI_W - 48, 1, UI_LINE);

        snprintf(row, sizeof(row), "SRAM    %u / %u KB",
                 (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                 (unsigned)(heap_caps_get_total_size(MALLOC_CAP_INTERNAL) / 1024));
        display_draw_text(24, 50, row, DISPLAY_FONT_TINY, UI_FG, UI_PANEL,
                          DISPLAY_DATUM_TL);
        snprintf(row, sizeof(row), "PSRAM   %u / %u KB",
                 (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
                 (unsigned)(heap_caps_get_total_size(MALLOC_CAP_SPIRAM) / 1024));
        display_draw_text(24, 62, row, DISPLAY_FONT_TINY, UI_FG, UI_PANEL,
                          DISPLAY_DATUM_TL);
        snprintf(row, sizeof(row), "/flash  %u / %u KB",
                 (unsigned)(used / 1024), (unsigned)(tot / 1024));
        display_draw_text(24, 74, row, DISPLAY_FONT_TINY, UI_FG, UI_PANEL,
                          DISPLAY_DATUM_TL);
        snprintf(row, sizeof(row), "CPU     %d MHz", s_cpu_mhz);
        display_draw_text(24, 86, row, DISPLAY_FONT_TINY, UI_FG, UI_PANEL,
                          DISPLAY_DATUM_TL);
        snprintf(row, sizeof(row), "UPTIME  %02u:%02u:%02u",
                 (unsigned)(up / 3600u), (unsigned)((up / 60u) % 60u),
                 (unsigned)(up % 60u));
        display_draw_text(24, 98, row, DISPLAY_FONT_TINY, UI_FG, UI_PANEL,
                          DISPLAY_DATUM_TL);
        if (s_batt.millivolt > 0) {
            snprintf(row, sizeof(row), "BATT    %u.%02u V  %u%%",
                     (unsigned)(s_batt.millivolt / 1000),
                     (unsigned)((s_batt.millivolt % 1000) / 10),
                     (unsigned)s_batt.percent);
        } else {
            snprintf(row, sizeof(row), "BATT    -");
        }
        display_draw_text(24, 110, row, DISPLAY_FONT_TINY, UI_FG, UI_PANEL,
                          DISPLAY_DATUM_TL);
        const char *ip = wifi_ip_str();
        snprintf(row, sizeof(row), "WI-FI   %s",
                 (ip && ip[0]) ? ip : "not connected");
        fit_text(val, sizeof(val), row, DISPLAY_FONT_TINY, UI_W - 48);
        display_draw_text(24, 122, val, DISPLAY_FONT_TINY, UI_FG, UI_PANEL,
                          DISPLAY_DATUM_TL);
        snprintf(buf, sizeof(buf), "%s  %s", app_version(), app_build_no());
        fit_text(val, sizeof(val), buf, DISPLAY_FONT_TINY, UI_W - 48);
        display_draw_text(24, 136, val, DISPLAY_FONT_TINY, UI_ACC_HI, UI_PANEL,
                          DISPLAY_DATUM_TL);

        display_draw_text(UI_W / 2, UI_H - 10,
                          "turn: pages   press: back", DISPLAY_FONT_TINY,
                          UI_MUTED, UI_BG, DISPLAY_DATUM_TC);
    } else {
        display_fill_round_rect(20, 31, 3, 9, 1, UI_ACC);
        display_draw_text(28, 31, "THIRD-PARTY", DISPLAY_FONT_TINY, UI_ACC_HI,
                          UI_PANEL, DISPLAY_DATUM_TL);

        static const char *const names[6] = {
            "DISPLAY", "PU2CLR SI4735", "LOVYANGFX",
            "LITTLEFS", "ESP-IDF", "SI4732"
        };
        static const char *const texts[6] = {
            "MIT - ESP32-SI4732 Radio / Max Arnold",
            "MIT - patch data Silicon Labs AN332",
            "BSD - license.txt (TFT_eSPI FreeBSD)",
            "MIT - joltwallet esp_littlefs",
            "Apache-2.0",
            "MIT - miniradio Contributors"
        };
        for (int i = 0; i < 6; ++i) {
            int y = 46 + i * 17;
            display_fill_round_rect(20, (int16_t)(y + 2), 2, 5, 1, UI_ACC);
            display_draw_text(28, (int16_t)y, names[i], DISPLAY_FONT_TINY,
                              UI_FG, UI_PANEL, DISPLAY_DATUM_TL);
            display_draw_text(28, (int16_t)(y + 8), texts[i],
                              DISPLAY_FONT_TINY, UI_MUTED, UI_PANEL,
                              DISPLAY_DATUM_TL);
        }
        display_draw_text(UI_W / 2, 146, "Full texts: LICENSE / NOTICE",
                          DISPLAY_FONT_TINY, UI_MUTED, UI_PANEL,
                          DISPLAY_DATUM_TC);
        display_draw_text(UI_W / 2, UI_H - 10,
                          "turn: pages   press: back", DISPLAY_FONT_TINY,
                          UI_MUTED, UI_BG, DISPLAY_DATUM_TC);
    }
}
