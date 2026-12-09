/*
 * SPDX-License-Identifier: MIT
 *
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * Decoder screens: text page, SSTV image, slot lists, message detail.
 *
 * This source file is licensed under the MIT License.
 */
#include <stdio.h>
#include <string.h>

#include "app.h"
#include "band.h"
#include "decode.h"
#include "hmi.h"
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

static uint16_t mode_color(void)
{
    const char *m = decode_mode_str();
    if (strcmp(m, "CW") == 0)     return UI_OK;
    if (strcmp(m, "RTTY") == 0)   return UI_BLUE;
    if (strcmp(m, "PSK31") == 0)  return UI_ACC;
    if (strcmp(m, "SSTV") == 0)   return UI_GOLD;
    if (strcmp(m, "WSPR") == 0)   return UI_MUTED;
    if (strcmp(m, "JS8") == 0)    return UI_GOLD;
    if (strcmp(m, "Olivia") == 0) return UI_OK;
    return UI_WARN;               /* FT8 / FT4 */
}

static uint16_t snr_color(int snr)
{
    if (snr >= -5)  return UI_OK;
    if (snr >= -15) return UI_WARN;
    return UI_RED;
}

/* 상단: 주파수 + 모드 배지 + 구분선 */
static void header_bar(void)
{
    char num[20];
    const char *unit = "";
    ui_fmt_freq(&s_ui, num, sizeof(num), &unit);
    display_draw_text(8, 2, num, DISPLAY_FONT_SMALL, UI_FG, UI_BG,
                      DISPLAY_DATUM_TL);
    int nw = display_text_width(num, DISPLAY_FONT_SMALL);
    display_draw_text((int16_t)(8 + nw + 4), 6, unit, DISPLAY_FONT_TINY,
                      UI_MUTED, UI_BG, DISPLAY_DATUM_TL);

    const char *ms = decode_mode_str();
    uint16_t mc = mode_color();
    int bw = display_text_width(ms, DISPLAY_FONT_TINY) + 14;
    int bx = UI_W - 8 - bw;
    display_fill_round_rect((int16_t)bx, 2, (uint16_t)bw, 14, 7, mc);
    display_draw_text((int16_t)(bx + bw / 2), 5, ms, DISPLAY_FONT_TINY, UI_BG,
                      mc, DISPLAY_DATUM_TC);
    display_fill_rect(0, 19, UI_W, 1, UI_LINE);
}

static void hint_bar(const char *left, const char *right)
{
    if (left && left[0]) {
        display_draw_text(8, UI_H - 12, left, DISPLAY_FONT_TINY, UI_MUTED,
                          UI_BG, DISPLAY_DATUM_TL);
    }
    if (right && right[0]) {
        display_draw_text(UI_W - 8, UI_H - 12, right, DISPLAY_FONT_TINY,
                          UI_MUTED, UI_BG, DISPLAY_DATUM_TR);
    }
}

/* --------------------------------------------------------------- text */

static void draw_text_screen(void)
{
    /* 입력 레벨 */
    int lv = decode_level();
    if (lv < 0) lv = 0;
    if (lv > 100) lv = 100;
    display_draw_text(8, 24, "LVL", DISPLAY_FONT_TINY, UI_MUTED, UI_BG,
                      DISPLAY_DATUM_TL);
    const int bx = 30, bw = UI_W - 38, by = 25, bh = 6;
    display_fill_round_rect(bx, by, (uint16_t)bw, (uint16_t)bh, 3, UI_TRACK);
    int fw = bw * lv / 100;
    if (fw > 3) {
        display_fill_round_rect(bx, by, (uint16_t)fw, (uint16_t)bh, 3,
                                lv > 80 ? UI_WARN : UI_OK);
    }

    const char *txt = decode_text();
    int len = (int)strlen(txt);
    const int per = 48;
    const int lines = 6;
    const int lh = 17;
    int start = len > per * lines ? len - per * lines : 0;

    if (len == 0) {
        display_draw_text(UI_W / 2, 84, "WAITING FOR SIGNAL",
                          DISPLAY_FONT_SMALL, UI_MUTED, UI_BG, DISPLAY_DATUM_TC);
        display_draw_text(UI_W / 2, 104, "tune the radio to a station",
                          DISPLAY_FONT_TINY, UI_MUTED, UI_BG, DISPLAY_DATUM_TC);
    } else {
        /* 표시할 줄을 먼저 모은 뒤, 마지막(최신) 줄만 강조한다. */
        int shown = 0;
        int row = 0;
        while (start < len && row < lines) {
            int n = len - start;
            if (n > per) n = per;
            char buf[56];
            memcpy(buf, txt + start, (size_t)n);
            buf[n] = '\0';
            bool last = (start + n >= len);
            if (last) {
                display_fill_round_rect(6, (int16_t)(34 + row * lh - 1),
                                        UI_W - 12, (uint16_t)lh, 6, UI_HSEL);
            }
            display_draw_text(12, (int16_t)(34 + row * lh), buf,
                              DISPLAY_FONT_SMALL,
                              last ? UI_ACC_HI : UI_FG,
                              last ? UI_HSEL : UI_BG, DISPLAY_DATUM_TL);
            start += n;
            ++row;
            ++shown;
        }
        (void)shown;
    }

    char h[40];
    snprintf(h, sizeof(h), "%s   GPIO %d", decode_mode_str(), decode_gpio());
    hint_bar(h, "HOLD: EXIT");
}

/* --------------------------------------------------------------- SSTV */

static void draw_image(void)
{
    int iw = 0, ih = 0, filled = 0;
    const uint8_t *img = decode_image(&iw, &ih, &filled);

    int pct = (iw > 0) ? (100 * filled / iw) : 0;
    if (pct > 100) pct = 100;

    /* 진행 바 */
    display_draw_text(8, 24, "RX", DISPLAY_FONT_TINY, UI_MUTED, UI_BG,
                      DISPLAY_DATUM_TL);
    const int bx = 26, bw2 = UI_W - 90, by = 25;
    display_fill_round_rect(bx, by, (uint16_t)bw2, 6, 3, UI_TRACK);
    int fw = bw2 * pct / 100;
    if (fw > 3) {
        display_fill_round_rect(bx, by, (uint16_t)fw, 6, 3, UI_GOLD);
    }
    char pb[16];
    snprintf(pb, sizeof(pb), "%d%%", pct);
    display_draw_text(UI_W - 8, 24, pb, DISPLAY_FONT_TINY, UI_GOLD, UI_BG,
                      DISPLAY_DATUM_TR);

    const int x = 10, y = 36, w = UI_W - 20, h = UI_H - 54;
    display_fill_round_rect(x, y, (uint16_t)w, (uint16_t)h, 6, UI_BG);
    if (!img || iw <= 0 || ih <= 0 || filled <= 0) {
        display_draw_text((int16_t)(x + w / 2), (int16_t)(y + h / 2),
                          "WAITING FOR SSTV", DISPLAY_FONT_TINY, UI_MUTED,
                          UI_BG, DISPLAY_DATUM_TC);
    } else {
        int pw = w / iw;
        if (pw < 1) pw = 1;
        int ph = h / ih;
        if (ph < 1) ph = 1;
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
    hint_bar("SSTV", "HOLD: EXIT");
}

/* --------------------------------------------------------------- list */

static void draw_list(void)
{
    int prog = decode_slot_progress();
    if (prog < 0) prog = 0;
    if (prog > 100) prog = 100;
    int left = decode_slot_left_ms() / 1000;
    int count = decode_result_count();
    int sel = decode_result_selected();

    /* 슬롯 진행 바 */
    display_draw_text(8, 24, "SLOT", DISPLAY_FONT_TINY, UI_MUTED, UI_BG,
                      DISPLAY_DATUM_TL);
    const int bx = 40, bw = 196, by = 24, bh = 9;
    display_fill_round_rect(bx, by, (uint16_t)bw, (uint16_t)bh, 4, UI_TRACK);
    int fw = bw * prog / 100;
    if (fw > 2) {
        display_fill_round_rect(bx, by, (uint16_t)fw, (uint16_t)bh, 4, UI_ACC);
    }
    char rb[32];
    snprintf(rb, sizeof(rb), "%ds   %d DEC", left, count);
    display_draw_text(UI_W - 8, 24, rb, DISPLAY_FONT_TINY, UI_MUTED, UI_BG,
                      DISPLAY_DATUM_TR);

    const int rows = 7;
    const int row_h = 15;
    int top = sel >= rows ? sel - rows + 1 : 0;

    for (int i = 0; i < rows; ++i) {
        int idx = top + i;
        int y = 38 + i * row_h;
        if (idx >= count) {
            if (count == 0 && i == 2) {
                display_draw_text(UI_W / 2, 82, "LISTENING...",
                                  DISPLAY_FONT_SMALL, UI_MUTED, UI_BG,
                                  DISPLAY_DATUM_TC);
                display_draw_text(UI_W / 2, 102,
                                  "waiting for the next slot",
                                  DISPLAY_FONT_TINY, UI_MUTED, UI_BG,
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
            display_fill_round_rect(5, (int16_t)(y - 1), UI_W - 10,
                                    (uint16_t)row_h, 6, UI_HSEL);
        }
        uint16_t bg = cur ? UI_HSEL : UI_BG;
        char tb[16];
        snprintf(tb, sizeof(tb), "%02d:%02d:%02d", r.hour, r.min, r.sec);
        display_draw_text(9, (int16_t)y, tb, DISPLAY_FONT_TINY,
                          cur ? UI_ACC_HI : UI_MUTED, bg, DISPLAY_DATUM_TL);
        display_draw_text(60, (int16_t)y, r.call, DISPLAY_FONT_TINY,
                          cur ? UI_ACC_HI : UI_FG, bg, DISPLAY_DATUM_TL);
        char sb[8];
        snprintf(sb, sizeof(sb), "%+d", r.snr);
        display_draw_text(120, (int16_t)y, sb, DISPLAY_FONT_TINY,
                          snr_color(r.snr), bg, DISPLAY_DATUM_TL);
        if (r.grid[0]) {
            display_draw_text(150, (int16_t)y, r.grid, DISPLAY_FONT_TINY,
                              cur ? UI_FG : UI_BLUE, bg, DISPLAY_DATUM_TL);
        }
        char mb[40];
        fit_text(mb, sizeof(mb), r.msg, DISPLAY_FONT_TINY, UI_W - 196);
        display_draw_text(190, (int16_t)y, mb, DISPLAY_FONT_TINY,
                          cur ? UI_ACC_HI : UI_FG, bg, DISPLAY_DATUM_TL);
    }

    char cnt[32];
    snprintf(cnt, sizeof(cnt), "%d / %d", count ? sel + 1 : 0, count);
    hint_bar("TURN: SELECT   CLICK: DETAIL", cnt);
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
    if (!decode_result_get(decode_result_selected(), &r)) {
        display_draw_text(UI_W / 2, 84, "NO MESSAGE", DISPLAY_FONT_SMALL,
                          UI_MUTED, UI_BG, DISPLAY_DATUM_TC);
        return;
    }

    display_fill_round_rect(6, 22, UI_W - 12, UI_H - 34, 10, UI_PANEL);

    /* 호출부호 + 색상 점 + 시간 */
    display_fill_circle(18, 34, 4, snr_color(r.snr));
    display_draw_text(28, 27, r.call, DISPLAY_FONT_SMALL, UI_ACC_HI, UI_PANEL,
                      DISPLAY_DATUM_TL);
    char head[40];
    snprintf(head, sizeof(head), "%02d:%02d:%02d UTC", r.hour, r.min, r.sec);
    display_draw_text(UI_W - 14, 27, head, DISPLAY_FONT_TINY, UI_MUTED,
                      UI_PANEL, DISPLAY_DATUM_TR);

    /* 메시지 (3줄 감싸기) */
    const int per = 38;
    int len = (int)strlen(r.msg);
    for (int i = 0; i < 3; ++i) {
        int start = i * per;
        if (start >= len) break;
        int n = len - start;
        if (n > per) n = per;
        char buf[42];
        memcpy(buf, r.msg + start, (size_t)n);
        buf[n] = '\0';
        display_draw_text(14, (int16_t)(48 + i * 15), buf, DISPLAY_FONT_SMALL,
                          UI_FG, UI_PANEL, DISPLAY_DATUM_TL);
    }

    int y = 96;
    if (r.grid[0]) {
        int km = 0, brg = 0;
        char gl[52];
        if (decode_grid_distance(r.grid, &km, &brg)) {
            snprintf(gl, sizeof(gl), "GRID %s   %d km   %d%c", r.grid, km, brg,
                     (char)0xB0);
        } else {
            snprintf(gl, sizeof(gl), "GRID %s", r.grid);
        }
        display_draw_text(14, (int16_t)y, gl, DISPLAY_FONT_SMALL, UI_BLUE,
                          UI_PANEL, DISPLAY_DATUM_TL);
        y += 17;
    }
    char line[56];
    snprintf(line, sizeof(line), "SNR %+d dB   DT %+d ms   DF %+d Hz", r.snr,
             r.dt_ms, r.df_hz);
    display_draw_text(14, (int16_t)y, line, DISPLAY_FONT_SMALL, UI_MUTED,
                      UI_PANEL, DISPLAY_DATUM_TL);

    int act = decode_detail_action();
    int w = 84;
    draw_action(14, 128, w, "SAVE", act == 0);
    draw_action(14 + w + 8, 128, w, "DELETE", act == 1);
    draw_action(14 + 2 * (w + 8), 128, w, "BACK", act == 2);

    hint_bar("TURN: MOVE   CLICK: OK", "HOLD: LIST");
}

/* --------------------------------------------------------------- draw */

void ui_decode_refresh(void)
{
    if (s_full) {
        display_fill_screen(UI_BG);
        s_full = false;
    } else {
        display_fill_rect(0, 0, UI_W, UI_H, UI_BG);
    }

    header_bar();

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

/* ------------------------------------------------ 디코드 옵션 메뉴 ---- */

static int s_dmenu_cur;

static void apply_qrg(uint32_t hz)
{
    int bi = band_index_for_freq(hz);
    if (bi < 0) {
        bi = s_ui.band_idx;
    }
    s_ui.band_idx = bi;
    /* 10 MHz 이하는 LSB, 그 이상은 USB 관례. SSTV HF 는 USB. */
    s_ui.mode = (hz < 10000000u) ? RADIO_MODE_LSB : RADIO_MODE_USB;
    s_ui.freq_hz = band_clamp_freq(bi, hz);
    sync_step();
    apply_step_snap();
    radio_apply();
    mark_change();
}

static int menu_count(void) { return 7; }

static void menu_label(int i, char *buf, size_t n)
{
    switch (i) {
    case 0: {
        uint32_t hz = decode_mode_qrg(decode_mode());
        snprintf(buf, n, "Go to %s QRG (%.4f %s)", decode_mode_str(),
                 (double)hz / 1000000.0, hz < 10000000u ? "LSB" : "USB");
    } break;
    case 1: snprintf(buf, n, "Save to /flash/decode"); break;
    case 2: snprintf(buf, n, "Auto-save: %s",
                     decode_autosave() ? "ON" : "OFF"); break;
    case 3: snprintf(buf, n, "Input: GPIO %d", decode_gpio()); break;
    case 4: snprintf(buf, n, "Change mode (%s)", decode_mode_str()); break;
    case 5: snprintf(buf, n, "Decode Settings"); break;
    default: snprintf(buf, n, "Exit decoder"); break;
    }
}

void decode_menu_draw(void)
{
    display_fill_screen(UI_BG);
    header_bar();
    display_draw_text(10, 24, "DECODER", DISPLAY_FONT_TINY, UI_MUTED, UI_BG,
                      DISPLAY_DATUM_TL);

    for (int i = 0; i < menu_count(); ++i) {
        int y = 32 + i * 19;
        bool cur = (i == s_dmenu_cur);
        uint16_t fill = cur ? UI_HSEL : UI_PANEL;
        display_fill_round_rect(6, (int16_t)y, UI_W - 12, 17, 8, fill);
        if (cur) {
            display_draw_round_rect(6, (int16_t)y, UI_W - 12, 17, 8, UI_ACC);
        }
        char b[52];
        menu_label(i, b, sizeof(b));
        display_draw_text(16, (int16_t)(y + 5), b, DISPLAY_FONT_TINY,
                          cur ? UI_ACC_HI : UI_FG, fill, DISPLAY_DATUM_TL);
    }
    hint_bar("TURN: MOVE   CLICK: OK", "HOLD: BACK");
}

void decode_menu_open(void)
{
    s_dmenu_cur = 0;
    s_hmi = HMI_DECODE_MENU;
    s_nav_ms = now_ms();
    decode_menu_draw();
}

void decode_menu_close(void)
{
    s_hmi = HMI_DECODE;
    s_nav_ms = now_ms();
    ui_decode_force_full();
    ui_decode_refresh();
}

void decode_menu_move(int d)
{
    s_dmenu_cur = (s_dmenu_cur + d + menu_count()) % menu_count();
    decode_menu_draw();
}

void decode_menu_press(void)
{
    switch (s_dmenu_cur) {
    case 0:
        apply_qrg(decode_mode_qrg(decode_mode()));
        toast("QRG SET");
        decode_menu_close();
        return;
    case 1:
        toast(decode_save_now() ? "SAVED /flash/decode" : "NOTHING TO SAVE");
        decode_menu_draw();
        return;
    case 2:
        decode_set_autosave(!decode_autosave());
        decode_menu_draw();
        return;
    case 3:
        decode_cycle_gpio(1);
        decode_menu_draw();
        return;
    case 4:
        decode_cycle_mode();
        decode_menu_draw();
        return;
    case 5:
        decode_cfg_open();
        return;
    default:
        decode_stop();
        app_back();
        return;
    }
}
