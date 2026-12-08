/*
 * SPDX-License-Identifier: MIT
 *
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * Side list, settings page, options sheet and keypad.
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

/* ------------------------------------------------------------- 옵션 시트 */

#define OPT_OV_W   296
#define OPT_OV_RH  22

void ui_draw_options(const ui_options_t *o)
{
    /* 옵션 시트: 둥근 카드 시트. 슬라이더 항목은 게이지, 목록은 카드 행 */
    char buf[28];

    int rows = o->slider ? 0 : (o->count < UI_OPT_ROWS ? o->count : UI_OPT_ROWS);
    int h = o->slider ? 96 : (30 + rows * OPT_OV_RH + 6);
    int x = (UI_W - OPT_OV_W) / 2;
    int y = (UI_H - h) / 2;
    if (y < 20) {
        y = 20;
    }

    /* 그림자 + 카드 (알파가 없으니 한 겹 offset 으로 띄운다) */
    display_fill_round_rect((int16_t)(x + 2), (int16_t)(y + 3),
                            OPT_OV_W, (uint16_t)h, 16, UI_LINE);
    display_fill_round_rect((int16_t)x, (int16_t)y, OPT_OV_W, (uint16_t)h, 16,
                            UI_PANEL);
    display_draw_round_rect((int16_t)x, (int16_t)y, OPT_OV_W, (uint16_t)h, 16,
                            UI_LINE);

    fit_text(buf, sizeof(buf), o->title ? o->title : "", DISPLAY_FONT_SMALL,
             OPT_OV_W - 66);
    display_draw_text((int16_t)(x + 14), (int16_t)(y + 6), buf,
                      DISPLAY_FONT_SMALL, UI_FG, UI_PANEL, DISPLAY_DATUM_TL);

    if (o->slider) {
        if (o->value == 0 && o->zero_label) {
            snprintf(buf, sizeof(buf), "%s", o->zero_label);
        } else if (o->value == 1 && o->one_label) {
            snprintf(buf, sizeof(buf), "%s", o->one_label);
        } else {
            snprintf(buf, sizeof(buf), "%d%s", o->value + o->value_offset,
                     o->unit ? o->unit : "");
        }
        display_draw_text((int16_t)(x + OPT_OV_W - 14), (int16_t)(y + 6), buf,
                          DISPLAY_FONT_SMALL, UI_ACC_HI, UI_PANEL,
                          DISPLAY_DATUM_TR);

        int bx = x + 18;
        int bw = OPT_OV_W - 36;
        int by = y + 46;
        int bh = 10;
        int span = (o->max > o->min) ? (o->max - o->min) : 1;
        int level = o->value - o->min;
        if (level < 0) { level = 0; }
        if (level > span) { level = span; }
        bar(bx, by, bw, bh, level, span, UI_ACC);

        int pos = bx + (bw - 1) * level / span;
        display_fill_round_rect((int16_t)(pos - 7), (int16_t)(by - 5), 14, 20,
                                7, UI_FG);

        if (o->min == 0 && o->zero_label) {
            snprintf(buf, sizeof(buf), "%s", o->zero_label);
        } else {
            snprintf(buf, sizeof(buf), "%d%s", o->min + o->value_offset,
                     o->unit ? o->unit : "");
        }
        display_draw_text((int16_t)bx, (int16_t)(by + 18), buf,
                          DISPLAY_FONT_TINY, UI_MUTED, UI_PANEL,
                          DISPLAY_DATUM_TL);
        snprintf(buf, sizeof(buf), "%d%s", o->max + o->value_offset,
                 o->unit ? o->unit : "");
        display_draw_text((int16_t)(bx + bw), (int16_t)(by + 18), buf,
                          DISPLAY_FONT_TINY, UI_MUTED, UI_PANEL,
                          DISPLAY_DATUM_TR);
        return;
    }

    snprintf(buf, sizeof(buf), "%d/%d", o->cursor + 1, o->count);
    display_draw_text((int16_t)(x + OPT_OV_W - 14), (int16_t)(y + 7), buf,
                      DISPLAY_FONT_TINY, UI_MUTED, UI_PANEL,
                      DISPLAY_DATUM_TR);

    int ry0 = y + 28;
    for (int i = 0; i < rows; ++i) {
        int idx = o->top + i;
        if (idx >= o->count) {
            break;
        }
        int ry = ry0 + i * OPT_OV_RH;
        bool cur = (idx == o->cursor);
        uint16_t bg = cur ? UI_ACC : UI_PANEL;
        if (cur) {
            display_fill_round_rect((int16_t)(x + 8), (int16_t)ry,
                                    OPT_OV_W - 16, OPT_OV_RH - 3, 9, bg);
        }
        uint16_t fg = cur ? 0xFFFF : UI_FG;
        const char *lbl = o->labels[idx];
        const char *tab = lbl ? strchr(lbl, '\t') : NULL;
        if (tab) {
            char left[24];
            char right[24];
            int ln = (int)(tab - lbl);
            if (ln > (int)sizeof(left) - 1) {
                ln = (int)sizeof(left) - 1;
            }
            memcpy(left, lbl, (size_t)ln);
            left[ln] = '\0';
            snprintf(right, sizeof(right), "%s", tab + 1);
            display_draw_text((int16_t)(x + 16), (int16_t)(ry + 4), left,
                              DISPLAY_FONT_SMALL, fg, bg,
                              DISPLAY_DATUM_TL);
            display_draw_text((int16_t)(x + OPT_OV_W - 26), (int16_t)(ry + 9),
                              right, DISPLAY_FONT_TINY,
                              cur ? 0xFFFF : UI_MUTED, bg,
                              DISPLAY_DATUM_TR);
        } else {
            fit_text(buf, sizeof(buf), lbl, DISPLAY_FONT_SMALL,
                     OPT_OV_W - 56);
            display_draw_text((int16_t)(x + 16), (int16_t)(ry + 4), buf,
                              DISPLAY_FONT_SMALL, fg, bg,
                              DISPLAY_DATUM_TL);
        }
        if (idx == o->cursor) {
            display_fill_round_rect((int16_t)(x + OPT_OV_W - 22),
                                    (int16_t)(ry + 7), 8, 8, 4, 0xFFFF);
        } else if (idx == o->sel) {
            display_fill_round_rect((int16_t)(x + OPT_OV_W - 21),
                                    (int16_t)(ry + 8), 6, 6, 3, UI_OK);
        }
    }
}

/* 하위 화면 공용 카드 목록 (Favorites / ATS list).
   두 줄 카드: 위=이름(16px), 아래=주파수/모드(8px), 선택 카드에 파란 테두리. */
void ui_draw_card_list(const char *title, const ui_list_t *l,
                       const char *hint)
{
    display_fill_screen(UI_BG);

    display_draw_text(10, 2, title, DISPLAY_FONT_SMALL, UI_FG, UI_BG,
                      DISPLAY_DATUM_TL);
    char buf[24];
    snprintf(buf, sizeof(buf), "%d/%d", l->cursor + 1, l->count);
    display_draw_text(UI_W - 10, 5, buf, DISPLAY_FONT_TINY, UI_MUTED, UI_BG,
                      DISPLAY_DATUM_TR);

    const int rows = 4;
    const int rh = 30;
    const int gap = 3;
    const int x0 = 6;
    const int w = UI_W - 12;
    int top = l->top;
    if (l->cursor < top) {
        top = l->cursor;
    } else if (l->cursor >= top + rows) {
        top = l->cursor - rows + 1;
    }

    for (int i = 0; i < rows; ++i) {
        int idx = top + i;
        if (idx >= l->count) {
            break;
        }
        int y = 22 + i * (rh + gap);
        bool cur = (idx == l->cursor);
        uint16_t fill = cur ? UI_HSEL : UI_PANEL;
        display_fill_round_rect((int16_t)x0, (int16_t)y, (uint16_t)w,
                                (uint16_t)rh, 12, fill);
        if (cur) {
            display_draw_round_rect((int16_t)x0, (int16_t)y, (uint16_t)w,
                                    (uint16_t)rh, 12, UI_ACC);
        }
        fit_text(buf, sizeof(buf), l->labels[idx], DISPLAY_FONT_SMALL, w - 24);
        display_draw_text((int16_t)(x0 + 14), (int16_t)(y + 3), buf,
                          DISPLAY_FONT_SMALL, cur ? UI_ACC_HI : UI_FG, fill,
                          DISPLAY_DATUM_TL);
        if (l->values && l->values[idx] && l->values[idx][0]) {
            fit_text(buf, sizeof(buf), l->values[idx], DISPLAY_FONT_TINY,
                     w - 24);
            display_draw_text((int16_t)(x0 + 14), (int16_t)(y + 19), buf,
                              DISPLAY_FONT_TINY, UI_MUTED, fill,
                              DISPLAY_DATUM_TL);
        }
    }

    if (hint) {
        display_draw_text(UI_W / 2, UI_H - 9, hint, DISPLAY_FONT_TINY,
                          UI_MUTED, UI_BG, DISPLAY_DATUM_TC);
    }
}

/* ------------------------------------------------------------- 키패드 */

static const char *const KP_ROWS[4] = {
    "1234567890",
    "qwertyuiop",
    "asdfghjkl-",
    "zxcvbnm._/",
};

static const char *const KP_SYMS[4] = {
    "!@#$%^&*()",
    "-_=+[]{}\\|;",
    ":;'\"<>?,./",
    "~`|\\-_=+{}",
};

char ui_keypad_char(int idx, bool upper, bool sym)
{
    if (idx < 0 || idx >= 40) {
        return 0;
    }
    if (sym) {
        return KP_SYMS[idx / 10][idx % 10];
    }
    char c = KP_ROWS[idx / 10][idx % 10];
    if (upper && c >= 'a' && c <= 'z') {
        c = (char)(c - 'a' + 'A');
    }
    return c;
}

void ui_draw_keypad(const ui_keypad_t *k)
{
    display_fill_screen(UI_BG);

    display_draw_text(10, 6, k->title ? k->title : "PASSWORD",
                      DISPLAY_FONT_TINY, UI_FG, UI_BG, DISPLAY_DATUM_TL);
    if (k->subtitle) {
        char sub[40];
        fit_text(sub, sizeof(sub), k->subtitle, DISPLAY_FONT_TINY, 160);
        display_draw_text(310, 6, sub, DISPLAY_FONT_TINY, UI_MUTED, UI_BG,
                          DISPLAY_DATUM_TR);
    }

    display_fill_round_rect(6, 20, 308, 22, 10, UI_PANEL);
    display_draw_round_rect(6, 20, 308, 22, 10, UI_LINE);
    char shown[UI_KEY_TEXT_MAX + 4];
    snprintf(shown, sizeof(shown), "%s_", k->text);
    char fit[UI_KEY_TEXT_MAX + 4];
    fit_text(fit, sizeof(fit), shown, DISPLAY_FONT_SMALL, 292);
    display_draw_text(12, 23, fit, DISPLAY_FONT_SMALL, UI_FG, UI_PANEL,
                      DISPLAY_DATUM_TL);

    for (int idx = 0; idx < 40; ++idx) {
        int col = idx % 10;
        int row = idx / 10;
        int x = 6 + col * 31;
        int y = 46 + row * 24;
        bool cur = (idx == k->cursor);
        display_fill_round_rect((int16_t)x, (int16_t)y, 29, 21, 6,
                                cur ? UI_HSEL : UI_CELL);
        if (cur) {
            display_draw_round_rect((int16_t)x, (int16_t)y, 29, 21, 6, UI_ACC);
        }
        char b[2] = { ui_keypad_char(idx, k->shift, k->sym), 0 };
        display_draw_text((int16_t)(x + 14), (int16_t)(y + 7), b,
                          DISPLAY_FONT_SMALL, cur ? UI_FG : UI_MUTED,
                          cur ? UI_HSEL : UI_CELL, DISPLAY_DATUM_TC);
    }

    static const char *const fn[5] = {"DEL", "aA", "!@#", "SPC", "OK"};
    for (int i = 0; i < 5; ++i) {
        int idx = 40 + i;
        int x = 3 + i * 63;
        int y = 146;
        bool cur = (idx == k->cursor);
        bool active = (i == 1 && k->shift) || (i == 2 && k->sym);
        display_fill_round_rect((int16_t)x, (int16_t)y, 60, 18, 8,
                                cur ? UI_HSEL : UI_CELL);
        if (cur) {
            display_draw_round_rect((int16_t)x, (int16_t)y, 60, 18, 8, UI_ACC);
        }
        const char *lbl = fn[i];
        if (i == 1 && k->shift) {
            lbl = "A";
        } else if (i == 2 && k->sym) {
            lbl = "abc";
        }
        display_draw_text((int16_t)(x + 30), (int16_t)(y + 5), lbl,
                          DISPLAY_FONT_TINY,
                          cur ? UI_FG : (active ? UI_ACC_HI : UI_MUTED),
                          cur ? UI_HSEL : UI_CELL, DISPLAY_DATUM_TC);
    }
}
