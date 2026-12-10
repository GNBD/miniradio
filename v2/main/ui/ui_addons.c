/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * Add-on Settings. 애드온은 설치 목록 없이 Files 화면에서 .lua 를 골라
 * 바로 실행하므로, 이 화면에는 실행 정책만 둔다.
 *   - Unknown sources : 서드파티 .lua 실행 허용
 *   - Root            : /flash 전체 읽기·GPIO·I2C·밝기 등 시스템 API 허용
 */
#include <stdio.h>
#include <string.h>

#include "display.h"
#include "ui.h"
#include "ui_int.h"
#include "app.h"
#include "hmi.h"
#include "addons.h"
#include "lang.h"
#include "ui_addons.h"
#include "ui_shell.h"

static void draw_switch(int x, int y, bool on)
{
    display_fill_round_rect((int16_t)x, (int16_t)y, 32, 16, 8,
                            on ? UI_OK : UI_TRACK);
    display_fill_round_rect((int16_t)(on ? x + 16 : x + 2),
                            (int16_t)(y + 2), 12, 12, 6,
                            on ? UI_FG : UI_MUTED);
}

/* ------------------------------------------------- Add-on Settings ------ */

static int s_set_cur;

void addons_settings_draw(void)
{
    display_fill_screen(UI_BG);
    ui_page_header(tr("Add-on Settings"), "");

    static const char *const keys[2] = {"Unknown sources", "Root"};
    for (int i = 0; i < 3; ++i) {
        int y = 30 + i * 30;
        bool cur = (i == s_set_cur);
        uint16_t fill = cur ? UI_HSEL : UI_PANEL;
        display_fill_round_rect(6, (int16_t)y, UI_W - 12, 26, 11, fill);
        if (cur) {
            display_draw_round_rect(6, (int16_t)y, UI_W - 12, 26, 11, UI_ACC);
        }
        if (i < 2) {
            display_draw_text(18, (int16_t)(y + 6), tr(keys[i]),
                              DISPLAY_FONT_SMALL, cur ? UI_ACC_HI : UI_FG,
                              fill, DISPLAY_DATUM_TL);
            bool on = (i == 0) ? addons_unknown_sources() : addons_root();
            draw_switch(UI_W - 50, y + 5, on);
        } else {
            display_draw_text(18, (int16_t)(y + 6), tr("Back"),
                              DISPLAY_FONT_SMALL, cur ? UI_ACC_HI : UI_FG,
                              fill, DISPLAY_DATUM_TL);
        }
    }
    display_draw_text(UI_W / 2, 128, tr("Run add-ons from Files"),
                      DISPLAY_FONT_TINY, UI_MUTED, UI_BG, DISPLAY_DATUM_TC);
    display_draw_text(UI_W / 2, 140, tr("pick a .lua file"),
                      DISPLAY_FONT_TINY, UI_MUTED, UI_BG, DISPLAY_DATUM_TC);
    display_draw_text(UI_W / 2, UI_H - 10,
                      tr("turn: move   press: change   hold: back"),
                      DISPLAY_FONT_TINY, UI_MUTED, UI_BG, DISPLAY_DATUM_TC);
}

void addons_settings_open(void)
{
    s_set_cur = 0;
    s_hmi = HMI_ADDON_SET;
    s_nav_ms = now_ms();
    addons_settings_draw();
}

void addons_settings_move(int d)
{
    s_set_cur = (s_set_cur + d + 3) % 3;
    addons_settings_draw();
}

void addons_settings_press(void)
{
    if (s_set_cur == 0) {
        addons_set_unknown_sources(!addons_unknown_sources());
    } else if (s_set_cur == 1) {
        addons_set_root(!addons_root());
    } else {
        shell_return();
        return;
    }
    addons_settings_draw();
}
