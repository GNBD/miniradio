/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * Language — 5x2 flag grid. Built-in English and Korean plus every .lua pack
 * found in /flash/lang. Picking one loads it and stores the choice in NVS.
 */
#include <stdio.h>
#include <string.h>

#include "display.h"
#include "ui.h"
#include "ui_int.h"
#include "app.h"
#include "hmi.h"
#include "lang.h"
#include "ui_lang.h"
#include "ui_flags.h"

static int s_cur;

static void flag(int x, int y, int w, int h, const char *code)
{
    /* 24x16 픽셀아트: 문자 1개 = 픽셀 1개, 보간 없이 1:1로 찍는다 */
    if (w != UI_FLAG_W || h != UI_FLAG_H) {
        display_fill_rect((int16_t)x, (int16_t)y, (uint16_t)w, (uint16_t)h,
                          UI_TRACK);
        return;
    }
    const char *const *rows = NULL;
    for (int i = 0; i < UI_FLAG_COUNT; ++i) {
        if (strcmp(UI_FLAGS[i].code, code) == 0) {
            rows = UI_FLAGS[i].rows;
            break;
        }
    }
    if (!rows) {
        /* 모르는 코드: 회색 대체 아이콘 */
        display_fill_rect((int16_t)x, (int16_t)y, (uint16_t)w, (uint16_t)h,
                          UI_TRACK);
        display_draw_round_rect((int16_t)x, (int16_t)y, (uint16_t)w,
                                (uint16_t)h, 1, UI_MUTED);
        display_draw_line((int16_t)(x + w / 2), (int16_t)y,
                          (int16_t)(x + w / 2), (int16_t)(y + h), UI_MUTED);
        display_draw_line((int16_t)x, (int16_t)(y + h / 2),
                          (int16_t)(x + w), (int16_t)(y + h / 2), UI_MUTED);
        return;
    }
    for (int r = 0; r < UI_FLAG_H; ++r) {
        const char *row = rows[r];
        int c = 0;
        while (c < UI_FLAG_W && row[c]) {
            char ch = row[c];
            if (ch != '.') {
                uint16_t col = ((uint8_t)ch < 128) ? UI_FLAG_PAL[(uint8_t)ch]
                                                   : 0;
                display_fill_rect((int16_t)(x + c), (int16_t)(y + r), 1, 1,
                                  col);
            }
            ++c;
        }
    }
}

static void lang_draw(void)
{
    display_fill_screen(UI_BG);
    char pg[16];
    snprintf(pg, sizeof(pg), "%d", lang_count());
    ui_page_header(tr("Language"), pg);

    const int tw = 57;
    const int th = 58;
    const int gapx = 4;
    const int gapy = 6;
    const int gx = (UI_W - (5 * tw + 4 * gapx)) / 2;
    const int gy = 26;

    for (int i = 0; i < 10; ++i) {
        int col = i % 5;
        int row = i / 5;
        int x = gx + col * (tw + gapx);
        int y = gy + row * (th + gapy);
        bool cur = (i == s_cur);
        uint16_t fill = cur ? UI_HSEL : UI_PANEL;
        display_fill_round_rect((int16_t)x, (int16_t)y, (uint16_t)tw,
                                (uint16_t)th, 14, fill);
        if (cur) {
            display_draw_round_rect((int16_t)x, (int16_t)y, (uint16_t)tw,
                                    (uint16_t)th, 14, UI_ACC);
        }
        if (i < lang_count()) {
            flag(x + tw / 2 - 12, y + 8, 24, 16, lang_flag_at(i));
            char name[20];
            fit_text(name, sizeof(name), lang_name_at(i), DISPLAY_FONT_TINY,
                     tw - 6);
            char code[6];
            snprintf(code, sizeof(code), "%s", lang_code_at(i));
            display_draw_text((int16_t)(x + tw / 2), (int16_t)(y + th - 26),
                              name, DISPLAY_FONT_TINY, cur ? UI_FG : UI_MUTED,
                              fill, DISPLAY_DATUM_TC);
            display_draw_text((int16_t)(x + tw / 2), (int16_t)(y + th - 14),
                              code, DISPLAY_FONT_TINY,
                              cur ? UI_ACC_HI : UI_LINE, fill,
                              DISPLAY_DATUM_TC);
        } else {
            display_draw_text((int16_t)(x + tw / 2), (int16_t)(y + 18), "+",
                              DISPLAY_FONT_LARGE, UI_LINE, fill,
                              DISPLAY_DATUM_TC);
            display_draw_text((int16_t)(x + tw / 2), (int16_t)(y + th - 14),
                              "/lang", DISPLAY_FONT_TINY, UI_LINE, fill,
                              DISPLAY_DATUM_TC);
        }
    }

    display_draw_text(UI_W / 2, UI_H - 9,
                      tr("turn: select   press: ok   hold: back"),
                      DISPLAY_FONT_TINY, UI_MUTED, UI_BG, DISPLAY_DATUM_TC);
}

void lang_open(void)
{
    int cur = 0;
    for (int i = 0; i < lang_count(); ++i) {
        if (strcmp(lang_code_at(i), lang_code()) == 0) {
            cur = i;
        }
    }
    s_cur = cur;
    s_hmi = HMI_LANG;
    s_nav_ms = now_ms();
    lang_draw();
}

void lang_redraw(void)
{
    lang_draw();
}

void lang_move(int d)
{
    int n = 10;
    s_cur = (s_cur + d + n) % n;
    lang_draw();
}

void lang_press(void)
{
    if (s_cur < lang_count()) {
        const char *code = lang_code_at(s_cur);
        lang_set(code);
        toast(lang_name_at(s_cur));
    } else {
        lang_rescan();
        lang_draw();
    }
}
