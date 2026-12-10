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
#include "esp_log.h"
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
 *   y  0..16   상태 바 (시계 / 저장 / 배터리 / 링크)
 *   y 18..43   칩 5개 (BAND MODE BW STEP VOL)
 *   y 45..103  히어로 카드: STEREO/MONO, 큰 주파수, 모드, RDS/EiBi 줄
 *   y104..135  RSSI / SNR 미터
 *   y136..149  주파수 눈금 자 (밴드 전체 + 현재 위치 바늘)
 *   y150..168  하단 상태 알약 (AGC / SM / AVC / SQ / DE)
 *
 * 모든 값은 현재 상태에서 읽는다 (장식용 배지 없음).
 * ====================================================================== */

#define CHIP_W    59
#define CHIP_GAP  3
#define CHIP_X0   6

/* 상단 칩: 라벨(작게) + 실제 값(크게) */
static void hero_tile(int x, int y, const char *label, const char *value,
                      bool focus)
{
    uint16_t fill = focus ? UI_HSEL : UI_PANEL;
    display_fill_round_rect((int16_t)x, (int16_t)y, CHIP_W, CHIP_H, 10, fill);
    if (focus) {
        display_draw_round_rect((int16_t)x, (int16_t)y, CHIP_W, CHIP_H, 10,
                                UI_ACC);
    }
    /* 라벨과 값이 겹치지 않게: 라벨 2..9, 값 10..25 (칩 높이 26) */
    display_draw_text((int16_t)(x + CHIP_W / 2), (int16_t)(y + 2), label,
                      DISPLAY_FONT_TINY, UI_MUTED, fill, DISPLAY_DATUM_TC);
    char v[14];
    fit_text(v, sizeof(v), value, DISPLAY_FONT_SMALL, CHIP_W - 4);
    display_draw_text((int16_t)(x + CHIP_W / 2), (int16_t)(y + 10), v,
                      DISPLAY_FONT_SMALL, focus ? UI_ACC_HI : UI_FG, fill,
                      DISPLAY_DATUM_TC);
}

void ui_draw_band_meta(const ui_state_t *s)
{
    if (ui_custom_active()) {
        return;
    }
    display_fill_rect(0, 17, UI_W, CHIP_Y + CHIP_H + 2 - 17, UI_BG);

    char buf[16];
    int x = CHIP_X0;
    int focus = s_quick_cursor;   /* 0 = 튜닝, 1..5 = 칩 */

    snprintf(buf, sizeof(buf), "%s", band_table[s->band_idx].name);
    hero_tile(x, CHIP_Y, "BAND", buf, focus == 1);
    x += CHIP_W + CHIP_GAP;

    snprintf(buf, sizeof(buf), "%s", ui_mode_str(s->mode));
    hero_tile(x, CHIP_Y, "MODE", buf, focus == 2);
    x += CHIP_W + CHIP_GAP;

    snprintf(buf, sizeof(buf), "%s", ui_bw_label(s));
    hero_tile(x, CHIP_Y, "BW", buf, focus == 3);
    x += CHIP_W + CHIP_GAP;

    ui_fmt_step(s, buf, sizeof(buf));
    hero_tile(x, CHIP_Y, "STEP", buf, focus == 4);
    x += CHIP_W + CHIP_GAP;

    snprintf(buf, sizeof(buf), "%u", (unsigned)s->volume);
    hero_tile(x, CHIP_Y, "VOL", buf, focus == 5);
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
    int x = HERO_X + 12;

    if (s->mode == RADIO_MODE_FM) {
        const char *txt = s->stereo ? "STEREO" : "MONO";
        uint16_t fg = s->stereo ? UI_OK : UI_MUTED;
        int w = display_text_width(txt, DISPLAY_FONT_TINY) + 14;
        display_fill_round_rect((int16_t)x, HERO_Y + 5, (uint16_t)w, 13, 6,
                                UI_CELL);
        display_draw_text((int16_t)(x + w / 2), HERO_Y + 11, txt,
                          DISPLAY_FONT_TINY, fg, UI_CELL, DISPLAY_DATUM_TC);
        x += w + 6;
    }
    if (s->preset_slot >= 0) {
        char p[16];
        snprintf(p, sizeof(p), "P%d", s->preset_slot + 1);
        int w = display_text_width(p, DISPLAY_FONT_TINY) + 14;
        display_fill_round_rect((int16_t)x, HERO_Y + 5, (uint16_t)w, 13, 6,
                                UI_CELL);
        display_draw_text((int16_t)(x + w / 2), HERO_Y + 11, p,
                          DISPLAY_FONT_TINY, UI_GOLD, UI_CELL,
                          DISPLAY_DATUM_TC);
    }
}

/* 히어로 카드 상단 오른쪽: 현재 모드 알약 */
static void hero_mode_pill(const ui_state_t *s)
{
    const char *m = ui_mode_str(s->mode);
    int w = display_text_width(m, DISPLAY_FONT_SMALL) + 20;
    int x = HERO_X + HERO_W - 12 - w;
    display_fill_round_rect((int16_t)x, HERO_Y + 4, (uint16_t)w, 18, 9,
                            UI_ACC);
    display_draw_text((int16_t)(x + w / 2), HERO_Y + 7, m,
                      DISPLAY_FONT_SMALL, 0xFFFF, UI_ACC,
                      DISPLAY_DATUM_TC);
}

/* 히어로 카드 하단: RDS (FM) 또는 EiBi 방송국 이름 — 실제 수신 정보만.
   주파수/단위와 겹치지 않도록 RDS_Y 는 주파수 베이스라인 아래에 둔다. */
static void hero_rds_line(const ui_state_t *s)
{
    static int off_ps;
    static int off_rt;
    const int x = HERO_X + 12;
    const int w = HERO_W - 24;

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
            uint16_t pw = display_draw_text((int16_t)cx, (int16_t)RDS_Y, ps,
                                            DISPLAY_FONT_SMALL, UI_ACC_HI,
                                            UI_PANEL, DISPLAY_DATUM_TL);
            cx += (int)pw + 10;
        }
        if (r->rt_valid && r->rt[0] && cx < x + w - 30) {
            marquee_line(cx, RDS_Y, x + w - cx, r->rt, DISPLAY_FONT_SMALL,
                         UI_MUTED, UI_PANEL, &off_rt);
        }
        (void)off_ps;
    } else {
        const char *en = eibi_current(s);
        if (en && en[0]) {
            marquee_line(x, RDS_Y, w, en, DISPLAY_FONT_SMALL, UI_MUTED,
                         UI_PANEL, &off_ps);
        }
    }
}

/* 히어로 카드 구석의 AFC 상태: 초록=락, 빨강=동작 중, "No"=이 모드 미지원.
   값은 하단 상태줄과 같은 s->rsq.afc_rail 에서 읽는다. */
static void hero_afc_badge(const ui_state_t *s)
{
    int state;
    if (s->mode != RADIO_MODE_FM || !s->have_rsq) {
        state = 0;
    } else {
        state = s->rsq.afc_rail ? 2 : 1;
    }
    const int right = HERO_X + HERO_W - 14;
    const int y = HERO_Y + HERO_H - 15;

    if (state == 0) {
        int w = display_text_width("AFC No", DISPLAY_FONT_TINY) + 10;
        display_fill_round_rect((int16_t)(right - w), (int16_t)y,
                                (uint16_t)w, 12, 6, UI_CELL);
        display_draw_text((int16_t)(right - 5), (int16_t)(y + 3), "AFC No",
                          DISPLAY_FONT_TINY, UI_MUTED, UI_CELL,
                          DISPLAY_DATUM_TR);
        return;
    }
    display_draw_text((int16_t)(right - 13), (int16_t)(y + 3), "AFC",
                      DISPLAY_FONT_TINY, UI_MUTED, UI_PANEL,
                      DISPLAY_DATUM_TR);
    uint16_t col = (state == 1) ? UI_OK : UI_RED;
    display_fill_round_rect((int16_t)(right - 8), (int16_t)(y + 3), 10, 10, 5,
                            col);
}

void ui_asset_freq(const ui_state_t *s)
{
    if (ui_custom_active()) {
        return;
    }
    display_fill_rect(0, HERO_Y, UI_W, HERO_H, UI_BG);
    display_fill_round_rect(HERO_X, HERO_Y, HERO_W, HERO_H, 16, UI_PANEL);

    hero_badges(s);
    hero_mode_pill(s);

    /* 큰 주파수는 카드 가운데 정렬, 단위는 오른쪽 아래에 붙인다 */
    char num[20];
    const char *unit = "";
    ui_fmt_freq(s, num, sizeof(num), &unit);
    uint16_t nw = display_text_width(num, DISPLAY_FONT_LARGE);
    uint16_t uw = display_text_width(unit, DISPLAY_FONT_SMALL);
    int total = (int)nw + 5 + (int)uw;
    int fx = HERO_X + (HERO_W - total) / 2;
    if (fx < HERO_X + 8) {
        fx = HERO_X + 8;
    }
    draw_freq_text(fx, HERO_Y + 10, num, DISPLAY_FONT_LARGE, UI_PANEL);
    display_draw_text((int16_t)(fx + nw + 5), (int16_t)(HERO_Y + 25), unit,
                      DISPLAY_FONT_SMALL, UI_MUTED, UI_PANEL,
                      DISPLAY_DATUM_TL);

    hero_rds_line(s);
    hero_afc_badge(s);
}

void ui_asset_status(const ui_state_t *s)
{
    (void)s;
}

void ui_asset_badges(const ui_state_t *s)
{
    (void)s;
}

/* 미터 한 줄: 라벨 / 막대 / 실제 값 + 단위 */
static void meter_row(int y, const char *label, int value, int max_value,
                      uint16_t color, const char *unit)
{
    display_draw_text(8, (int16_t)(y + 4), label, DISPLAY_FONT_TINY, UI_MUTED,
                      UI_BG, DISPLAY_DATUM_TL);
    bar(34, y + 6, 210, 6, value, max_value, color);
    char v[8];
    snprintf(v, sizeof(v), "%d", value);
    display_draw_text(250, (int16_t)y, v, DISPLAY_FONT_SMALL, UI_FG, UI_BG,
                      DISPLAY_DATUM_TL);
    display_draw_text(282, (int16_t)(y + 5), unit, DISPLAY_FONT_TINY,
                      UI_MUTED, UI_BG, DISPLAY_DATUM_TL);
}

/* 주파수 눈금 자: 밴드 전체 범위 위에 현재 주파수 바늘을 올린다 */
static void dial_ruler(const ui_state_t *s)
{
    const band_desc_t *bd = &band_table[s->band_idx];
    uint32_t lo = bd->min_hz;
    uint32_t hi = bd->max_hz;
    if (hi <= lo) {
        hi = lo + 1;
    }
    const int x0 = 10;
    const int x1 = UI_W - 10;
    const int w = x1 - x0;
    const int base = RULER_Y + RULER_H - 2;

    char lb[16];
    fmt_freq_short(lo, s->mode, lb, sizeof(lb));
    display_draw_text(x0, RULER_Y, lb, DISPLAY_FONT_TINY, UI_MUTED, UI_BG,
                      DISPLAY_DATUM_TL);
    fmt_freq_short(hi, s->mode, lb, sizeof(lb));
    display_draw_text(x1, RULER_Y, lb, DISPLAY_FONT_TINY, UI_MUTED, UI_BG,
                      DISPLAY_DATUM_TR);

    display_fill_rect((int16_t)x0, (int16_t)base, (uint16_t)w, 1, UI_LINE);
    const int ticks = 40;
    for (int i = 0; i <= ticks; ++i) {
        int x = x0 + w * i / ticks;
        int th = (i % 5 == 0) ? 5 : 3;
        display_fill_rect((int16_t)x, (int16_t)(base - th), 1,
                          (uint16_t)th, (i % 5 == 0) ? UI_MUTED : UI_LINE);
    }

    uint32_t f = s->freq_hz;
    if (f < lo) { f = lo; }
    if (f > hi) { f = hi; }
    int nx = x0 + (int)((uint64_t)(f - lo) * (uint64_t)w / (uint64_t)(hi - lo));
    display_fill_round_rect((int16_t)(nx - 2), (int16_t)(base - 9), 4, 11, 2,
                            UI_ACC);
}

/* 하단 상태 알약 5개: AGC / SM / AVC / SQ / DE (모두 실제 설정값) */
static void bottom_pills(const ui_state_t *s)
{
    char agc[16];
    char sm[12];
    char avc[12];
    char sq[16];
    char de[12];
    /* FM 은 0..31 dB(s_fm_softmute), AM/SSB 는 0..63 dB(s_softmute). */
    uint8_t sm_val = (s->mode == RADIO_MODE_FM) ? s_fm_softmute : s_softmute;

    snprintf(agc, sizeof(agc), "AGC %s", agc_label());
    if (sm_val == 0) {
        snprintf(sm, sizeof(sm), "SM OFF");
    } else {
        snprintf(sm, sizeof(sm), "SM %u", (unsigned)sm_val);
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
    /* Anything that is acting on the audio right now is red, so the bottom
       strip doubles as a "what is doing something" row. */
    bool agc_on = (s_agc_idx < 0) || strcmp(agc_label(), "OFF") != 0;
    bool sm_on = (s->have_rsq && s->rsq.soft_mute) || sm_val > 0;
    bool avc_on = (s_avc > 0) && (s->mode == RADIO_MODE_AM ||
                                  s->mode == RADIO_MODE_LSB ||
                                  s->mode == RADIO_MODE_USB);
    bool sq_on = s_squelch_on && s_squelch_muted;

    txt[0] = agc;
    col[0] = agc_on ? UI_RED : UI_MUTED;
    txt[1] = sm;
    col[1] = sm_on ? UI_RED : UI_MUTED;
    txt[2] = avc;
    col[2] = avc_on ? UI_RED : UI_MUTED;
    txt[3] = sq;
    col[3] = sq_on ? UI_RED : UI_MUTED;
    txt[4] = de;
    col[4] = UI_MUTED;

    const int w = CHIP_W;
    const int gap = CHIP_GAP;
    for (int i = 0; i < 5; ++i) {
        int x = CHIP_X0 + i * (w + gap);
        display_fill_round_rect((int16_t)x, STRIP_Y, (uint16_t)w,
                                (uint16_t)(STRIP_H - 2), 9, UI_CELL);
        char t[18];
        fit_text(t, sizeof(t), txt[i], DISPLAY_FONT_TINY, w - 6);
        display_draw_text((int16_t)(x + w / 2), STRIP_Y + 8, t,
                          DISPLAY_FONT_TINY, col[i], UI_CELL,
                          DISPLAY_DATUM_TC);
    }
}

/* BOTTOM = BAND MAP 설정일 때: 대역 지도 (미터/알약 자리) */
static void bottom_band_map(const ui_state_t *s)
{
    const int bx = HERO_X;
    const int bw = HERO_W;
    const int cy = SIG_Y;
    const int ch = UI_H - SIG_Y - 4;
    display_fill_round_rect((int16_t)bx, (int16_t)cy, (uint16_t)bw,
                            (uint16_t)ch, 12, UI_PANEL);
    display_draw_round_rect((int16_t)bx, (int16_t)cy, (uint16_t)bw,
                            (uint16_t)ch, 12, UI_LINE);

    const band_desc_t *bd = &band_table[s->band_idx];
    uint32_t step = bd->step_hz ? bd->step_hz : 100000u;
    int64_t half = (int64_t)step * 10;
    if (half <= 0) {
        half = 1;
    }
    int64_t center = (int64_t)s->freq_hz;
    int cx = bx + bw / 2;
    int mw = bw - 24;
    int base = cy + 18;

    display_fill_rect((int16_t)(bx + 8), (int16_t)base, (uint16_t)(bw - 16), 1,
                      UI_LINE);

    int64_t f0 = ((center - half) / (int64_t)step) * (int64_t)step;
    for (int64_t f = f0; f <= center + half; f += (int64_t)step) {
        if (f < (int64_t)bd->min_hz || f > (int64_t)bd->max_hz) {
            continue;
        }
        int x = cx + (int)((f - center) * (mw / 2) / half);
        bool major = (((f / (int64_t)step) % 5) == 0);
        int th = major ? 6 : 3;
        display_fill_rect((int16_t)x, (int16_t)(base - th), 1, (uint16_t)th,
                          major ? UI_MUTED : UI_LINE);
        if (major && x > bx + 30 && x < bx + bw - 30) {
            char lb[16];
            fmt_freq_short((uint32_t)f, s->mode, lb, sizeof(lb));
            display_draw_text((int16_t)x, (int16_t)(base + 2), lb,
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
        display_fill_rect((int16_t)x, (int16_t)(base - 9), 2, 4, UI_ACC);
    }

    display_fill_rect((int16_t)(cx - 1), (int16_t)(cy + 10), 2,
                      (uint16_t)(base - (cy + 10) + 3), UI_FG);
    display_fill_rect((int16_t)(cx - 3), (int16_t)(cy + 9), 7, 3, UI_FG);
}

void ui_asset_sig(const ui_state_t *s)
{
    if (ui_custom_active()) {
        return;
    }
    adv_hist_add(s);

    display_fill_rect(0, SIG_Y, UI_W, UI_H - SIG_Y, UI_BG);

    if (s_sig_view == 1) {
        bottom_band_map(s);
        dial_ruler(s);
        return;
    }

    int rssi = s->have_rsq ? s->rsq.rssi : 0;
    int snr = s->have_rsq ? s->rsq.snr : 0;
    if (rssi > 63) { rssi = 63; }
    if (snr > 63) { snr = 63; }
    meter_row(SIG_Y, "RSSI", rssi, 63, UI_ACC, "dBuV");
    meter_row(SIG_Y + 16, "SNR", snr, 63, snr < 10 ? UI_WARN : UI_OK, "dB");
    dial_ruler(s);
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
