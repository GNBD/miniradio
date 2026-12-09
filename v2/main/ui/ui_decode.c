/*
 * SPDX-License-Identifier: MIT
 *
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * Decoder screens: text page, SSTV image, slot lists and message detail.
 *
 * This source file is licensed under the MIT License.
 */
#include <stdio.h>
#include <string.h>

#include "app.h"
#include "decode.h"
#include "display.h"
#include "ui.h"
#include "ui_int.h"
#include "ui_shell.h"

static bool s_full = true;

void ui_decode_force_full(void)
{
    s_full = true;
}

/* ------------------------------------------------------------- helpers */

static void decode_header(const char *right)
{
    char num[20];
    const char *unit = "";
    ui_fmt_freq(&s_ui, num, sizeof(num), &unit);
    int nw = display_text_width(num, DISPLAY_FONT_SMALL);
    display_draw_text(8, 2, num, DISPLAY_FONT_SMALL, UI_FG, UI_BG,
                      DISPLAY_DATUM_TL);
    display_draw_text((int16_t)(8 + nw + 4), 6, unit, DISPLAY_FONT_TINY,
                      UI_MUTED, UI_BG, DISPLAY_DATUM_TL);
    display_draw_text(UI_W - 8, 6, right, DISPLAY_FONT_TINY, UI_ACC_HI, UI_BG,
                      DISPLAY_DATUM_TR);
    display_fill_rect(0, 17, UI_W, 1, UI_LINE);
}

static void decode_panel(int y)
{
    display_fill_round_rect(6, (int16_t)y, UI_W - 12,
                            (uint16_t)(UI_H - y - 2), 10, UI_PANEL);
}

static void mode_gpio(char *out, size_t n)
{
    snprintf(out, n, "%s  GPIO %d", decode_mode_str(), decode_gpio());
}

/* --------------------------------------------------------------- text */

static void draw_text_screen(void)
{
    decode_panel(21);
    char st[32];
    mode_gpio(st, sizeof(st));
    display_draw_text(14, 24, st, DISPLAY_FONT_TINY, UI_MUTED, UI_PANEL,
                      DISPLAY_DATUM_TL);
    display_draw_text(100, 24, "SIG", DISPLAY_FONT_TINY, UI_MUTED, UI_PANEL,
                      DISPLAY_DATUM_TL);
    bar(126, 26, UI_W - 148, 4, decode_level(), 100, UI_OK);

    const char *txt = decode_text();
    int len = (int)strlen(txt);
    const int per = 44;
    const int lines = 6;
    int start = len > per * lines ? len - per * lines : 0;
    if (len == 0) {
        display_draw_text(UI_W / 2, 78, "WAIT...", DISPLAY_FONT_SMALL,
                          UI_MUTED, UI_PANEL, DISPLAY_DATUM_TC);
    } else {
        for (int i = 0; i < lines && start < len; ++i) {
            int n = len - start;
            if (n > per) {
                n = per;
            }
            char buf[48];
            memcpy(buf, txt + start, (size_t)n);
            buf[n] = '\0';
            display_draw_text(14, (int16_t)(38 + i * 19), buf,
                              DISPLAY_FONT_SMALL, UI_FG, UI_PANEL,
                              DISPLAY_DATUM_TL);
            start += n;
        }
    }
    display_draw_text(UI_W / 2, UI_H - 12,
                      "TURN:TUNE   CLICK:MODE   HOLD:EXIT", DISPLAY_FONT_TINY,
                      UI_MUTED, UI_BG, DISPLAY_DATUM_TC);
}

/* --------------------------------------------------------------- SSTV */

static void draw_image(void)
{
    int iw = 0, ih = 0, filled = 0;
    const uint8_t *img = decode_image(&iw, &ih, &filled);
    decode_panel(21);
    const int x = 10, y = 25, w = UI_W - 20, h = UI_H - 46;
    display_fill_round_rect(x, y, (uint16_t)w, (uint16_t)h, 6, UI_BG);
    if (!img || iw <= 0 || ih <= 0 || filled <= 0) {
        display_draw_text((int16_t)(x + w / 2), (int16_t)(y + h / 2),
                          "WAITING FOR SSTV", DISPLAY_FONT_TINY, UI_MUTED,
                          UI_BG, DISPLAY_DATUM_TC);
    } else {
        int pw = w / iw;
        if (pw < 1) { pw = 1; }
        int ph = h / ih;
        if (ph < 1) { ph = 1; }
        for (int col = 0; col < filled && col < iw; ++col) {
            for (int row = 0; row < ih; ++row) {
                uint8_t v = img[row * iw + col];
                uint16_t g = (uint16_t)UI_RGB((v >> 3), (v >> 2), (v >> 3));
                display_fill_rect((int16_t)(x + col * pw),
                                  (int16_t)(y + row * ph), (uint16_t)pw,
                                  (uint16_t)ph, g);
            }
        }
    }
    char st[40];
    snprintf(st, sizeof(st), "SSTV  %.0f%%  %s", 100.0f * (float)filled / (float)iw,
             decode_gpio() >= 0 ? "" : "");
    display_draw_text(10, UI_H - 16, st, DISPLAY_FONT_TINY, UI_MUTED, UI_BG,
                      DISPLAY_DATUM_TL);
    display_draw_text(UI_W - 10, UI_H - 16, "CLICK:MODE  HOLD:EXIT",
                      DISPLAY_FONT_TINY, UI_MUTED, UI_BG, DISPLAY_DATUM_TR);
}

/* --------------------------------------------------------------- list */

static void draw_list(void)
{
    decode_panel(21);
    display_draw_text(12, 23, "UTC    CALL       SNR  DT    DF    MESSAGE",
                      DISPLAY_FONT_TINY, UI_MUTED, UI_PANEL, DISPLAY_DATUM_TL);

    int count = decode_result_count();
    int sel = decode_result_selected();
    const int rows = 7;
    const int row_h = 17;
    int top = sel >= rows ? sel - rows + 1 : 0;

    for (int i = 0; i < rows; ++i) {
        int idx = top + i;
        int y = 34 + i * row_h;
        if (idx >= count) {
            if (count == 0 && i == 2) {
                display_draw_text(UI_W / 2, 76, "LISTENING...",
                                  DISPLAY_FONT_SMALL, UI_MUTED, UI_PANEL,
                                  DISPLAY_DATUM_TC);
            }
            continue;
        }
        dsp_result_t r;
        if (!decode_result_get(idx, &r)) {
            continue;
        }
        bool cur = (idx == sel);
        if (cur) {
            display_fill_round_rect(9, (int16_t)(y - 2), UI_W - 18,
                                    (uint16_t)(row_h - 2), 7, UI_HSEL);
        }
        char line[64];
        snprintf(line, sizeof(line), "%02d%02d%02d %-10s %+4d %+4d %5d %s",
                 r.hour, r.min, r.sec, r.call, r.snr, r.dt_ms, r.df_hz, r.msg);
        char fitted[64];
        fit_text(fitted, sizeof(fitted), line, DISPLAY_FONT_TINY, UI_W - 24);
        display_draw_text(12, (int16_t)y, fitted, DISPLAY_FONT_TINY,
                          cur ? UI_ACC_HI : UI_FG, cur ? UI_HSEL : UI_PANEL,
                          DISPLAY_DATUM_TL);
    }

    char cnt[32];
    snprintf(cnt, sizeof(cnt), "%d / %d", count ? sel + 1 : 0, count);
    display_draw_text(UI_W - 10, UI_H - 12, cnt, DISPLAY_FONT_TINY, UI_MUTED,
                      UI_BG, DISPLAY_DATUM_TR);
    display_draw_text(10, UI_H - 12, "TURN:SELECT  CLICK:DETAIL  HOLD:EXIT",
                      DISPLAY_FONT_TINY, UI_MUTED, UI_BG, DISPLAY_DATUM_TL);
}

/* ------------------------------------------------------------- detail */

static void draw_action(int x, int y, int w, const char *label, bool cur)
{
    uint16_t fill = cur ? UI_HSEL : UI_CELL;
    display_fill_round_rect((int16_t)x, (int16_t)y, (uint16_t)w, 18, 9, fill);
    if (cur) {
        display_draw_round_rect((int16_t)x, (int16_t)y, (uint16_t)w, 18, 9,
                                UI_ACC);
    }
    display_draw_text((int16_t)(x + w / 2), (int16_t)(y + 6), label,
                      DISPLAY_FONT_TINY, cur ? UI_ACC_HI : UI_FG, fill,
                      DISPLAY_DATUM_TC);
}

static void draw_detail(void)
{
    dsp_result_t r;
    decode_panel(21);
    if (!decode_result_get(decode_result_selected(), &r)) {
        display_draw_text(UI_W / 2, 80, "NO MESSAGE", DISPLAY_FONT_SMALL,
                          UI_MUTED, UI_PANEL, DISPLAY_DATUM_TC);
        return;
    }

    char head[48];
    snprintf(head, sizeof(head), "%s  %02d:%02d:%02d UTC", r.call, r.hour, r.min,
             r.sec);
    display_draw_text(14, 24, head, DISPLAY_FONT_SMALL, UI_ACC_HI, UI_PANEL,
                      DISPLAY_DATUM_TL);

    /* message, wrapped over three lines */
    const int per = 38;
    int len = (int)strlen(r.msg);
    for (int i = 0; i < 3; ++i) {
        int start = i * per;
        if (start >= len) {
            break;
        }
        int n = len - start;
        if (n > per) { n = per; }
        char buf[42];
        memcpy(buf, r.msg + start, (size_t)n);
        buf[n] = '\0';
        display_draw_text(14, (int16_t)(40 + i * 15), buf, DISPLAY_FONT_SMALL,
                          UI_FG, UI_PANEL, DISPLAY_DATUM_TL);
    }

    int y = 90;
    if (r.grid[0]) {
        int km = 0, brg = 0;
        char gl[48];
        if (decode_grid_distance(r.grid, &km, &brg)) {
            snprintf(gl, sizeof(gl), "GRID %s   %d km   %d deg", r.grid, km, brg);
        } else {
            snprintf(gl, sizeof(gl), "GRID %s", r.grid);
        }
        display_draw_text(14, (int16_t)y, gl, DISPLAY_FONT_SMALL, UI_MUTED,
                          UI_PANEL, DISPLAY_DATUM_TL);
        y += 17;
    }
    char line[56];
    snprintf(line, sizeof(line), "SNR %+d dB   DT %+d ms   %d Hz", r.snr, r.dt_ms,
             r.df_hz);
    display_draw_text(14, (int16_t)y, line, DISPLAY_FONT_SMALL, UI_MUTED,
                      UI_PANEL, DISPLAY_DATUM_TL);
    if (r.info[0]) {
        display_draw_text(UI_W - 14, (int16_t)y, r.info, DISPLAY_FONT_SMALL,
                          UI_GOLD, UI_PANEL, DISPLAY_DATUM_TR);
    }

    int act = decode_detail_action();
    int w = 84;
    draw_action(14, 128, w, "SAVE", act == 0);
    draw_action(14 + w + 8, 128, w, "DELETE", act == 1);
    draw_action(14 + 2 * (w + 8), 128, w, "BACK", act == 2);

    display_draw_text(UI_W / 2, UI_H - 12,
                      "TURN:MOVE   CLICK:OK   HOLD:LIST", DISPLAY_FONT_TINY,
                      UI_MUTED, UI_BG, DISPLAY_DATUM_TC);
}

/* --------------------------------------------------------------- draw */

void ui_decode_refresh(void)
{
    if (s_full) {
        display_fill_screen(UI_BG);
        s_full = false;
    } else {
        display_fill_rect(0, 0, UI_W, 18, UI_BG);
        display_fill_rect(0, 18, UI_W, UI_H - 18, UI_BG);
    }

    char right[32];
    if (decode_mode_is_list()) {
        snprintf(right, sizeof(right), "%s  LIST", decode_mode_str());
    } else if (strcmp(decode_mode_str(), "SSTV") == 0) {
        snprintf(right, sizeof(right), "SSTV  GPIO %d", decode_gpio());
    } else {
        snprintf(right, sizeof(right), "%s  GPIO %d", decode_mode_str(),
                 decode_gpio());
    }
    decode_header(right);

    if (decode_mode_is_list()) {
        if (decode_detail_open()) {
            draw_detail();
        } else {
            draw_list();
        }
        return;
    }
    if (strcmp(decode_mode_str(), "SSTV") == 0) {
        draw_image();
        return;
    }
    draw_text_screen();
}

/* ---------------------------------------------------- Decode Settings */

static int s_dcfg_cur;

static void dcfg_switch(int x, int y, bool on)
{
    display_fill_round_rect((int16_t)x, (int16_t)y, 32, 16, 8,
                            on ? UI_OK : UI_TRACK);
    display_fill_round_rect((int16_t)(on ? x + 18 : x + 2), (int16_t)(y + 2),
                            12, 12, 6, on ? UI_FG : UI_MUTED);
}

void decode_cfg_open(void)
{
    s_dcfg_cur = 0;
    s_hmi = HMI_DECODE_CFG;
    s_nav_ms = now_ms();
    decode_cfg_draw();
}

void decode_cfg_draw(void)
{
    display_fill_screen(UI_BG);
    ui_page_header("Decode Settings", "input / save");

    static const char *const labels[6] = {
        "Input GPIO", "Decode mode", "Auto Wi-Fi Off", "Auto-save files",
        "Save now", "Back"
    };
    char vals[6][24];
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
            char v[26];
            fit_text(v, sizeof(v), vals[i], DISPLAY_FONT_TINY, 130);
            display_draw_text(UI_W - 18, (int16_t)(y + 7), v,
                              DISPLAY_FONT_TINY, cur ? UI_FG : UI_MUTED,
                              fill, DISPLAY_DATUM_TR);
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
