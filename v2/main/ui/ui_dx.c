/*
 * SPDX-License-Identifier: MIT
 *
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * DX / panel layouts and radio composite screens.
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
#include "ui_asset.h"
#include "app.h"
#define ADV_HIST 64
static uint8_t s_hist_rssi[ADV_HIST];
static uint8_t s_hist_snr[ADV_HIST];
static int s_hist_n;
static int s_hist_pos;
static uint32_t s_eibi_freq;
static int64_t  s_eibi_utc_min = -1;
static char     s_eibi_name[160];



/* DX 시그너처 지오는 ui_draw_dx_signal/2(미사용)와 함께 제거됨 */







static void draw_freq_text(int x, int y, const char *num, display_font_t font,
                           uint16_t bg)
{
    display_draw_text((int16_t)x, (int16_t)y, num, font, UI_FG, bg,
                      DISPLAY_DATUM_TL);
    if (!s_digit_mode) {
        return;
    }
    int dc = 0;
    for (int i = 0; num[i]; ++i) {
        if (isdigit((unsigned char)num[i])) {
            dc++;
        }
    }
    int target = dc - 1 - s_digit_place;
    if (target < 0 || target >= dc) {
        return;
    }
    int k = 0;
    int ci = -1;
    for (int i = 0; num[i]; ++i) {
        if (isdigit((unsigned char)num[i])) {
            if (k == target) {
                ci = i;
                break;
            }
            k++;
        }
    }
    if (ci < 0) {
        return;
    }
    char pre[24];
    int pl = ci;
    if (pl > (int)sizeof(pre) - 1) {
        pl = (int)sizeof(pre) - 1;
    }
    memcpy(pre, num, (size_t)pl);
    pre[pl] = '\0';
    int dx = x + display_text_width(pre, font);
    char one[2] = { num[ci], '\0' };
    display_draw_text((int16_t)dx, (int16_t)y, one, font, UI_BLUE, bg,
                      DISPLAY_DATUM_TL);
}

static void adv_hist_add(const ui_state_t *s)
{
    if (!s->have_rsq) {
        return;
    }
    int r = s->rsq.rssi;
    int n = s->rsq.snr;
    if (r > 63) { r = 63; }
    if (n > 63) { n = 63; }
    s_hist_rssi[s_hist_pos] = (uint8_t)r;
    s_hist_snr[s_hist_pos] = (uint8_t)n;
    s_hist_pos = (s_hist_pos + 1) % ADV_HIST;
    if (s_hist_n < ADV_HIST) {
        s_hist_n++;
    }
}


/* ======================================================================
 * 메인 화면: 카드 레이아웃 (320x170)
 *
 *   y 0..21   상태 바 (시계 / 저장 / 배터리 / 신호)
 *   y 24..54  핵심 타일 5개 (BAND MODE BW STEP VOL)
 *   y 56..118 히어로 카드: STEREO/MONO, 큰 주파수, 모드, RDS/EiBi 줄
 *   y 120..146 RSSI / SNR 미터
 *   y 148..166 하단 상태 알약 (AGC / SM / AVC / SQ / DE)
 *
 * 모든 값은 현재 상태에서 읽는다 (장식용 배지 없음).
 * ====================================================================== */

#define TILE_Y   24
#define TILE_W   60
#define TILE_H   30
#define TILE_GAP 2
#define TILE_X0  6

#define MTR_Y    120

static void hero_tile(int x, int y, const char *label, const char *value,
                      bool focus)
{
    uint16_t fill = focus ? UI_HSEL : UI_PANEL;
    display_fill_round_rect((int16_t)x, (int16_t)y, TILE_W, TILE_H, 8, fill);
    if (focus) {
        display_draw_round_rect((int16_t)x, (int16_t)y, TILE_W, TILE_H, 8,
                                UI_ACC);
    }
    display_draw_text((int16_t)(x + TILE_W / 2), (int16_t)(y + 4), label,
                      DISPLAY_FONT_TINY, UI_MUTED, fill, DISPLAY_DATUM_TC);
    char v[14];
    fit_text(v, sizeof(v), value, DISPLAY_FONT_SMALL, TILE_W - 6);
    display_draw_text((int16_t)(x + TILE_W / 2), (int16_t)(y + 13), v,
                      DISPLAY_FONT_SMALL, UI_FG, fill, DISPLAY_DATUM_TC);
}

void ui_draw_band_meta(const ui_state_t *s)
{
    if (ui_custom_active()) {
        return;
    }
    display_fill_rect(0, 22, UI_W, 34, UI_BG);

    char buf[16];
    int x = TILE_X0;

    snprintf(buf, sizeof(buf), "%s", band_table[s->band_idx].name);
    hero_tile(x, TILE_Y, "BAND", buf, false);
    x += TILE_W + TILE_GAP;

    snprintf(buf, sizeof(buf), "%s", ui_mode_str(s->mode));
    hero_tile(x, TILE_Y, "MODE", buf, false);
    x += TILE_W + TILE_GAP;

    snprintf(buf, sizeof(buf), "%s", ui_bw_label(s));
    hero_tile(x, TILE_Y, "BW", buf, false);
    x += TILE_W + TILE_GAP;

    ui_fmt_step(s, buf, sizeof(buf));
    hero_tile(x, TILE_Y, "STEP", buf, false);
    x += TILE_W + TILE_GAP;

    snprintf(buf, sizeof(buf), "%u", (unsigned)s->volume);
    hero_tile(x, TILE_Y, "VOL", buf, false);
}


static const char *eibi_current(const ui_state_t *s)
{
    int64_t utc = eibi_utc_now();
    int64_t utc_min = utc / 60;
    if (s->freq_hz != s_eibi_freq || utc_min != s_eibi_utc_min) {
        s_eibi_freq = s->freq_hz;
        s_eibi_utc_min = utc_min;
        s_eibi_name[0] = '\0';
        eibi_lookup((uint16_t)(s->freq_hz / 1000), utc,
                    s_eibi_name, sizeof(s_eibi_name));
    }
    return s_eibi_name;
}

/* 폭을 넘는 문자열은 흐르게(marquee) 그린다 */
static void marquee_line(int x, int y, int w, const char *text,
                         display_font_t font, uint16_t fg, uint16_t bg,
                         int *off)
{
    if (!text || !*text || w <= 0) {
        return;
    }
    int tw = display_text_width(text, font);
    if (tw <= w) {
        display_draw_text((int16_t)x, (int16_t)y, text, font, fg, bg,
                          DISPLAY_DATUM_TL);
        return;
    }
    int span = tw + 24;
    *off = (*off + 1) % span;
    display_set_clip((int16_t)x, (int16_t)y, (uint16_t)w, 16);
    display_draw_text((int16_t)(x - *off), (int16_t)y, text, font, fg, bg,
                      DISPLAY_DATUM_TL);
    display_draw_text((int16_t)(x - *off + span), (int16_t)y, text, font, fg,
                      bg, DISPLAY_DATUM_TL);
    display_clear_clip();
}

/* 히어로 카드 좌상단: STEREO/MONO (FM 실제 상태) + 프리셋 번호 */
static void hero_badges(const ui_state_t *s)
{
    int x = HERO_X + 10;
    if (s->mode == RADIO_MODE_FM) {
        const char *txt = s->stereo ? "STEREO" : "MONO";
        uint16_t col = s->stereo ? UI_OK : UI_MUTED;
        uint16_t bg = s->stereo ? UI_CELL : UI_CELL;
        int w = display_text_width(txt, DISPLAY_FONT_TINY) + 12;
        display_fill_round_rect((int16_t)x, HERO_Y + 4, (uint16_t)w, 12, 6,
                                bg);
        display_draw_text((int16_t)(x + w / 2), HERO_Y + 6, txt,
                          DISPLAY_FONT_TINY, col, bg, DISPLAY_DATUM_TC);
        x += w + 6;
    }
    if (s->preset_slot >= 0) {
        char p[16];
        snprintf(p, sizeof(p), "P%d", s->preset_slot + 1);
        int w = display_text_width(p, DISPLAY_FONT_TINY) + 12;
        display_fill_round_rect((int16_t)x, HERO_Y + 4, (uint16_t)w, 12, 6,
                                UI_CELL);
        display_draw_text((int16_t)(x + w / 2), HERO_Y + 6, p,
                          DISPLAY_FONT_TINY, UI_GOLD, UI_CELL,
                          DISPLAY_DATUM_TC);
    }
}

/* 히어로 카드 상단 오른쪽: 현재 모드 알약 */
static void hero_mode_pill(const ui_state_t *s)
{
    const char *m = ui_mode_str(s->mode);
    int w = display_text_width(m, DISPLAY_FONT_TINY) + 16;
    int x = HERO_X + HERO_W - 10 - w;
    display_fill_round_rect((int16_t)x, HERO_Y + 4, (uint16_t)w, 14, 7,
                            UI_ACC);
    display_draw_text((int16_t)(x + w / 2), HERO_Y + 7, m, DISPLAY_FONT_TINY,
                      UI_BLACK, UI_ACC, DISPLAY_DATUM_TC);
}

/* 히어로 카드 하단: RDS (FM) 또는 EiBi 방송국 이름 — 실제 수신 정보만 */
static void hero_rds_line(const ui_state_t *s)
{
    static int off_ps;
    static int off_rt;
    const int x = HERO_X + 10;
    const int w = HERO_W - 20;
    const int y = HERO_Y + 42;

    if (s->mode == RADIO_MODE_FM) {
        if (!s->rds_on) {
            return;
        }
        const rds_info_t *r = s->rds;
        if (!r) {
            return;
        }
        int cx = x;
        if (r->ps_valid && r->ps[0]) {
            char ps[12];
            snprintf(ps, sizeof(ps), "%s", r->ps);
            uint16_t pw = display_draw_text((int16_t)cx, (int16_t)y, ps,
                                            DISPLAY_FONT_SMALL, UI_ACC_HI,
                                            UI_PANEL, DISPLAY_DATUM_TL);
            cx += (int)pw + 10;
        }
        if (r->rt_valid && r->rt[0] && cx < x + w - 30) {
            marquee_line(cx, y, x + w - cx, r->rt, DISPLAY_FONT_SMALL,
                         UI_MUTED, UI_PANEL, &off_rt);
        }
        (void)off_ps;
    } else {
        const char *en = eibi_current(s);
        if (en && en[0]) {
            marquee_line(x, y, w, en, DISPLAY_FONT_SMALL, UI_MUTED, UI_PANEL,
                         &off_ps);
        }
    }
}

void ui_asset_freq(const ui_state_t *s)
{
    if (ui_custom_active()) {
        return;
    }
    display_fill_rect(0, HERO_Y, UI_W, HERO_H, UI_BG);
    display_fill_round_rect(HERO_X, HERO_Y, HERO_W, HERO_H, 14, UI_PANEL);

    hero_badges(s);
    hero_mode_pill(s);

    char num[20];
    const char *unit = "";
    ui_fmt_freq(s, num, sizeof(num), &unit);
    draw_freq_text(HERO_X + 12, HERO_Y + 18, num, DISPLAY_FONT_LARGE,
                   UI_PANEL);
    uint16_t fw = display_text_width(num, DISPLAY_FONT_LARGE);
    display_draw_text((int16_t)(HERO_X + 12 + fw + 5),
                      (int16_t)(HERO_Y + 34), unit, DISPLAY_FONT_SMALL,
                      UI_MUTED, UI_PANEL, DISPLAY_DATUM_TL);

    hero_rds_line(s);
}

void ui_asset_status(const ui_state_t *s)
{
    (void)s;
}

void ui_asset_badges(const ui_state_t *s)
{
    (void)s;
}

/* 하단 미터: RSSI / SNR (SI4732 실제 값) */
static void meter_row(int y, const char *label, int value, uint16_t color,
                      const char *unit)
{
    display_draw_text(8, (int16_t)y, label, DISPLAY_FONT_TINY, UI_MUTED,
                      UI_BG, DISPLAY_DATUM_TL);
    bar(40, y + 1, 186, 7, value, 63, color);
    char v[8];
    snprintf(v, sizeof(v), "%d", value);
    display_draw_text(272, (int16_t)y, v, DISPLAY_FONT_SMALL, UI_FG, UI_BG,
                      DISPLAY_DATUM_TR);
    display_draw_text(278, (int16_t)(y + 1), unit, DISPLAY_FONT_TINY,
                      UI_MUTED, UI_BG, DISPLAY_DATUM_TL);
}

/* 하단 상태 알약 5개: AGC / SM / AVC / SQ / DE (모두 실제 설정값) */
static void bottom_pills(const ui_state_t *s)
{
    char agc[16];
    char sm[12];
    char avc[12];
    char sq[16];
    char de[12];

    snprintf(agc, sizeof(agc), "AGC %s", agc_label());
    if (s_softmute == 0) {
        snprintf(sm, sizeof(sm), "SM OFF");
    } else {
        snprintf(sm, sizeof(sm), "SM %u", (unsigned)s_softmute);
    }
    snprintf(avc, sizeof(avc), "AVC %u", (unsigned)s_avc);
    int sl = ui_mode_slot(s->mode);
    if (s_squelch_on) {
        snprintf(sq, sizeof(sq), "SQ %s%u",
                 s_squelch_type[sl] ? "S" : "R",
                 (unsigned)s_squelch_thr[sl]);
    } else {
        snprintf(sq, sizeof(sq), "SQ OFF");
    }
    snprintf(de, sizeof(de), "%s", s_deemph_75 ? "75us" : "50us");

    const char *txt[5];
    uint16_t col[5];
    txt[0] = agc;
    col[0] = UI_MUTED;
    txt[1] = sm;
    col[1] = s_softmute ? UI_MUTED : UI_MUTED;
    txt[2] = avc;
    col[2] = UI_MUTED;
    txt[3] = sq;
    col[3] = (s_squelch_on && s_squelch_muted) ? UI_WARN : UI_MUTED;
    txt[4] = de;
    col[4] = UI_MUTED;

    const int w = 58;
    const int gap = 2;
    const int x0 = (UI_W - (5 * w + 4 * gap)) / 2;
    for (int i = 0; i < 5; ++i) {
        int x = x0 + i * (w + gap);
        display_fill_round_rect((int16_t)x, 150, (uint16_t)w, 16, 8,
                                UI_CELL);
        char t[18];
        fit_text(t, sizeof(t), txt[i], DISPLAY_FONT_TINY, w - 6);
        display_draw_text((int16_t)(x + w / 2), 154, t, DISPLAY_FONT_TINY,
                          col[i], UI_CELL, DISPLAY_DATUM_TC);
    }
}

/* BOTTOM = BAND MAP 설정일 때: 대역 지도 (하단 미터/알약 자리) */
static void bottom_band_map(const ui_state_t *s)
{
    const int bx = HERO_X;
    const int bw = HERO_W;
    const int cy = MTR_Y;
    const int ch = UI_H - MTR_Y - 2;
    display_fill_round_rect((int16_t)bx, (int16_t)cy, (uint16_t)bw,
                            (uint16_t)ch, 10, UI_PANEL);
    display_draw_round_rect((int16_t)bx, (int16_t)cy, (uint16_t)bw,
                            (uint16_t)ch, 10, UI_LINE);

    const band_desc_t *bd = &band_table[s->band_idx];
    uint32_t step = bd->step_hz ? bd->step_hz : 100000u;
    int64_t half = (int64_t)step * 10;
    if (half <= 0) {
        half = 1;
    }
    int64_t center = (int64_t)s->freq_hz;
    int cx = bx + bw / 2;
    int mw = bw - 24;
    int base = cy + 22;

    display_fill_rect((int16_t)(bx + 8), (int16_t)base, (uint16_t)(bw - 16), 1,
                      UI_LINE);

    int64_t f0 = ((center - half) / (int64_t)step) * (int64_t)step;
    for (int64_t f = f0; f <= center + half; f += (int64_t)step) {
        if (f < (int64_t)bd->min_hz || f > (int64_t)bd->max_hz) {
            continue;
        }
        int x = cx + (int)((f - center) * (mw / 2) / half);
        bool major = (((f / (int64_t)step) % 5) == 0);
        int th = major ? 7 : 4;
        display_fill_rect((int16_t)x, (int16_t)(base - th), 1, (uint16_t)th,
                          major ? UI_MUTED : UI_LINE);
        if (major && x > bx + 30 && x < bx + bw - 30) {
            char lb[16];
            fmt_freq_short((uint32_t)f, s->mode, lb, sizeof(lb));
            display_draw_text((int16_t)x, (int16_t)(base + 3), lb,
                              DISPLAY_FONT_TINY, UI_MUTED, UI_PANEL,
                              DISPLAY_DATUM_TC);
        }
    }

    uint32_t marks[64];
    int n = band_marks(s->band_idx, marks, 64);
    for (int i = 0; i < n; ++i) {
        int64_t f = (int64_t)marks[i];
        if (f < center - half || f > center + half) {
            continue;
        }
        int x = cx + (int)((f - center) * (mw / 2) / half);
        display_fill_rect((int16_t)x, (int16_t)(base - 12), 2, 4, UI_ACC);
    }

    display_fill_rect((int16_t)(cx - 1), (int16_t)(cy + 14), 2,
                      (uint16_t)(base - (cy + 14) + 3), UI_FG);
    display_fill_rect((int16_t)(cx - 3), (int16_t)(cy + 13), 7, 3, UI_FG);
}

void ui_asset_sig(const ui_state_t *s)
{
    if (ui_custom_active()) {
        return;
    }
    adv_hist_add(s);

    display_fill_rect(0, MTR_Y, UI_W, UI_H - MTR_Y, UI_BG);

    if (s_sig_view == 1) {
        bottom_band_map(s);
        return;
    }

    int rssi = s->have_rsq ? s->rsq.rssi : 0;
    int snr = s->have_rsq ? s->rsq.snr : 0;
    if (rssi > 63) { rssi = 63; }
    if (snr > 63) { snr = 63; }
    meter_row(MTR_Y + 1, "RSSI", rssi, UI_OK, "dBuV");
    meter_row(MTR_Y + 14, "SNR", snr, snr < 10 ? UI_WARN : UI_ACC, "dB");
    bottom_pills(s);
}

/* 하단 4번째 줄 전체(미터 + 알약 또는 밴드맵) */
void ui_draw_adv_signal4b(const ui_state_t *s)
{
    if (s_hold_ring) {
        return;
    }
    if (ui_custom_active()) {
        ui_custom_render(s);
        return;
    }
    s_radio_draw_seq++;
    ui_asset_sig(s);
}

/* Sleep 남은 시간: 상단 바 가운데 (실제 타이머 값) */
void ui_draw_sleep_badge(void)
{
    if (!(s_sleep_min > 0 && s_sleep_armed)) {
        return;
    }
    int32_t remain = (int32_t)(s_sleep_deadline - now_ms());
    if (remain < 0) {
        remain = 0;
    }
    int sec = (int)((remain + 999) / 1000);
    if (sec > 99 * 60 + 59) {
        sec = 99 * 60 + 59;
    }
    char b[20];
    snprintf(b, sizeof(b), "SLEEP %d:%02d", sec / 60, sec % 60);
    display_fill_rect(90, 0, 140, HDR_H - 1, UI_BG);
    display_draw_text(UI_W / 2, 6, b, DISPLAY_FONT_TINY, UI_ACC, UI_BG,
                      DISPLAY_DATUM_TC);
}

/* ---------------- 에셋 (개별 요소, 자기 영역만 갱신) ---------------- */

void ui_asset_header(const ui_state_t *s)
{
    draw_header_tabs(UI_TAB_RADIO, s);
    draw_header_msg(s);
}

void ui_asset_band(const ui_state_t *s)
{
    ui_draw_band_meta(s);
}

void ui_asset_sleep(const ui_state_t *s)
{
    (void)s;
    ui_draw_sleep_badge();
}

/* ---------------- 화면 조합 ---------------- */

static void ui_draw_all_adv4(const ui_state_t *s)
{
    s_radio_draw_seq++;
    display_fill_screen(UI_BG);
    ui_asset_draw(s, UI_ASSET_ALL);
}

void ui_draw_all(const ui_state_t *s)
{
    if (s_hold_ring) {
        return;
    }
    if (ui_custom_active()) {
        ui_custom_render(s);
        return;
    }
    ui_draw_all_adv4(s);
}

void ui_draw_radio_freq(const ui_state_t *s)
{
    if (ui_custom_active()) {
        return;
    }
    s_radio_draw_seq++;
    ui_draw_all_adv4(s);
}

void ui_draw_radio_panel(const ui_state_t *s)
{
    if (ui_custom_active()) {
        ui_custom_render(s);
        return;
    }
    ui_draw_all_adv4(s);
}
