/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * Add-ons screen: /flash/addons list, Unknown sources and Root toggles.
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

#define ADD_ROWS 4

static int s_cur;
static int s_top;
static int s_count;
static addon_info_t s_list[ADDON_MAX];

static int rows(void)
{
    return s_count;       /* installed add-ons only */
}

static void reload(void)
{
    s_count = addons_scan(s_list, ADDON_MAX);
    if (s_cur >= rows()) {
        s_cur = rows() - 1;
    }
    if (s_cur < 0) {
        s_cur = 0;
    }
    if (s_cur < s_top) {
        s_top = s_cur;
    }
    if (s_cur >= s_top + ADD_ROWS) {
        s_top = s_cur - ADD_ROWS + 1;
    }
}

static void draw_switch(int x, int y, bool on)
{
    display_fill_round_rect((int16_t)x, (int16_t)y, 32, 16, 8,
                            on ? UI_OK : UI_TRACK);
    display_fill_round_rect((int16_t)(on ? x + 16 : x + 2),
                            (int16_t)(y + 2), 12, 12, 6,
                            on ? UI_FG : UI_MUTED);
}

static bool is_trusted(int i)
{
    return (i >= 0 && i < s_count) ? s_list[i].trusted : false;
}

static void draw_row(int i, int y)
{
    bool cur = (i == s_cur);
    uint16_t fill = cur ? UI_HSEL : UI_PANEL;
    display_fill_round_rect(6, (int16_t)y, UI_W - 12, 29, 12, fill);
    if (cur) {
        display_draw_round_rect(6, (int16_t)y, UI_W - 12, 29, 12, UI_ACC);
    }

    char label[40];
    char value[20];
    value[0] = '\0';
    bool toggle = false;
    bool on = false;

    if (i < s_count) {
        const addon_info_t *a = &s_list[i];
        fit_text(label, sizeof(label), a->name, DISPLAY_FONT_SMALL, 170);
        if (a->type == 0) {
            snprintf(value, sizeof(value), "%s", "APP");
        } else {
            char rel[64];
            snprintf(rel, sizeof(rel), "addons/%s", a->file);
            toggle = true;
            on = addons_enabled(rel);
            snprintf(value, sizeof(value), "%s", on ? "ON" : "OFF");
        }
        /* Lua 파일 아이콘 */
        display_fill_round_rect(16, (int16_t)(y + 10), 8, 10, 3,
                                cur ? UI_ACC_HI : UI_MUTED);
        display_draw_line(26, (int16_t)(y + 12), 32, (int16_t)(y + 17),
                          cur ? UI_ACC_HI : UI_MUTED);
        display_draw_line(26, (int16_t)(y + 22), 32, (int16_t)(y + 17),
                          cur ? UI_ACC_HI : UI_MUTED);
    } else if (i == s_count) {
        snprintf(label, sizeof(label), "%s", tr("Unknown sources"));
        toggle = true;
        on = addons_unknown_sources();
        display_fill_round_rect(17, (int16_t)(y + 9), 14, 14, 4,
                                cur ? UI_ACC_HI : UI_MUTED);
    } else {
        snprintf(label, sizeof(label), "%s", tr("Root"));
        toggle = true;
        on = addons_root();
        display_fill_round_rect(17, (int16_t)(y + 10), 14, 10, 3,
                                cur ? UI_ACC_HI : UI_MUTED);
        display_fill_round_rect(21, (int16_t)(y + 7), 5, 4, 2,
                                cur ? UI_ACC_HI : UI_MUTED);
    }

    display_draw_text(40, (int16_t)(y + 4), label, DISPLAY_FONT_SMALL,
                      cur ? UI_FG : UI_FG, fill, DISPLAY_DATUM_TL);

    if (i < s_count) {
        if (toggle) {
            draw_switch(UI_W - 50, y + 6, on);
        } else {
            display_draw_text(UI_W - 16, (int16_t)(y + 8), value,
                              DISPLAY_FONT_TINY,
                              cur ? UI_ACC_HI : UI_MUTED, fill,
                              DISPLAY_DATUM_TR);
            display_draw_text(UI_W - 46, (int16_t)(y + 8), ">" ,
                              DISPLAY_FONT_TINY, UI_MUTED, fill,
                              DISPLAY_DATUM_TR);
        }
        if (!is_trusted(i)) {
            display_draw_text(40, (int16_t)(y + 18), "third-party",
                              DISPLAY_FONT_TINY, UI_WARN, fill,
                              DISPLAY_DATUM_TL);
        } else {
            display_draw_text(40, (int16_t)(y + 18),
                              s_list[i].type ? tr("Background") : tr("Add-on"),
                              DISPLAY_FONT_TINY, UI_MUTED, fill,
                              DISPLAY_DATUM_TL);
        }
    } else {
        draw_switch(UI_W - 50, y + 6, on);
    }
}

static void addons_draw(void)
{
    display_fill_screen(UI_BG);
    char right[24];
    snprintf(right, sizeof(right), "%d/%d", s_count, addons_bg_running());
    ui_page_header(tr("Add-ons"), right);

    if (s_count == 0) {
        display_draw_text(UI_W / 2, 70, tr("NO ADD-ONS IN /flash/addons"),
                          DISPLAY_FONT_TINY, UI_MUTED, UI_BG,
                          DISPLAY_DATUM_TC);
        display_draw_text(UI_W / 2, 86,
                          tr("Upload a .lua file with the web file page"),
                          DISPLAY_FONT_TINY, UI_MUTED, UI_BG,
                          DISPLAY_DATUM_TC);
    }
    for (int i = 0; i < ADD_ROWS; ++i) {
        int idx = s_top + i;
        if (idx >= rows()) {
            break;
        }
        draw_row(idx, 24 + i * 31);
    }

    display_draw_text(UI_W / 2, UI_H - 10,
                      tr("turn: on/off   press: run   hold: back"),
                      DISPLAY_FONT_TINY, UI_MUTED, UI_BG, DISPLAY_DATUM_TC);
}

void addons_open(void)
{
    s_cur = 0;
    s_top = 0;
    reload();
    s_hmi = HMI_ADDONS;
    s_nav_ms = now_ms();
    addons_draw();
}

void addons_redraw(void)
{
    reload();
    addons_draw();
}

void addons_move(int d)
{
    if (rows() <= 0) {
        return;
    }
    s_cur = (s_cur + d + rows()) % rows();
    /* 목록은 이동 중에 바뀌지 않는다: 재스캔/CRC 없이 다시 그리기만 한다. */
    addons_draw();
}

void addons_press(void)
{
    if (s_cur < s_count) {
        const addon_info_t *a = &s_list[s_cur];
        char rel[64];
        snprintf(rel, sizeof(rel), "addons/%s", a->file);
        if (a->type == 1) {
            bool on = addons_enabled(rel);
            addons_set_enabled(rel, !on);
            addons_bg_tick(now_ms() + 5000);
            addons_draw();
            return;
        }
        if (!a->trusted && !addons_unknown_sources()) {
            toast(tr("Unknown sources is off"));
            addons_draw();
            return;
        }
        if (addons_run_path(rel)) {
            s_hmi = HMI_LUA;
            display_fill_screen(UI_BG);
            display_flush();
            return;
        }
        toast(addons_last_error());
        addons_draw();
        return;
    }
    addons_draw();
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
        addons_bg_tick(now_ms() + 5000);
    } else if (s_set_cur == 1) {
        addons_set_root(!addons_root());
    } else {
        shell_return();
        return;
    }
    addons_settings_draw();
}
