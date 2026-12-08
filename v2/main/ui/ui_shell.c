/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * UI shell.
 *   - 5x2 page-turned category grid (Settings top level)
 *   - category pages: rounded card rows with icon, label, subtitle and
 *     the live value / toggle / chevron
 *   - 3x2 quick popup overlay
 *   - rounded level sliders for volume / brightness
 *   - small non-blocking animation engine (menu slide, popup rise)
 *
 * Everything shown here is a live value taken from the radio/board state;
 * there are no decorative badges.
 *
 * This source file is licensed under the MIT License.
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>

#include "esp_log.h"
#include "display.h"
#include "ui.h"
#include "ui_int.h"
#include "ui_shell.h"
#include "app.h"
#include "hmi.h"
#include "menu_data.h"
#include "band.h"
#include "eibi.h"
#include "decode.h"
#include "audio.h"

/* ------------------------------------------------------------------ 정의 */

bool s_anim_on = true;

enum {
    SH_OPT = 0,   /* 옵션 목록 열기 (page, arg) */
    SH_VOL,       /* 볼륨 슬라이더 */
    SH_BRT,       /* 밝기 슬라이더 */
    SH_ANIM,      /* 애니메이션 토글 */
    SH_TGL,       /* 즉시 토글 (arg = TG_*) */
    SH_ACT,       /* 라디오 동작 (arg = RM_*) */
    SH_PAGE,      /* 하위 화면 (arg = PG_*) */
    SH_STORE,     /* 현재 주파수를 프리셋에 저장 */
};

enum { REQ_ANY = 0, REQ_FM, REQ_AM, REQ_SSB };

enum {
    TG_RDS = 0, TG_STEREO, TG_DEEMPH, TG_LINEFLT,
    TG_BLE, TG_PSAVE, TG_AUTOBRT,
};

enum {
    PG_WIFI = 0, PG_TIME, PG_FAV, PG_ATS, PG_EIBI, PG_SPLASH,
    PG_QSET, PG_ABOUT, PG_DECODE, PG_CLOCK, PG_WEATHER, PG_BLERST,
};

typedef struct {
    const char *label;
    const char *sub;
    uint8_t     kind;
    uint8_t     arg;
    uint8_t     page;      /* SH_OPT: 옵션 페이지 (HMI_MENU / HMI_SET) */
    uint8_t     req;       /* REQ_* */
} sh_entry_t;

typedef struct {
    const char *label;
    const char *tile;      /* 타일용 짧은 이름 (NULL 이면 label) */
    uint8_t     icon;
    uint8_t     launch;    /* 1 = 타일을 누르면 바로 실행 (PG_*) */
    uint8_t     count;
    const sh_entry_t *items;
} sh_cat_t;

#define ITEM(l, s, k, a)        { l, s, k, (uint8_t)(a), HMI_MENU, REQ_ANY }
#define ITEMR(l, s, k, a, r)    { l, s, k, (uint8_t)(a), HMI_MENU, (uint8_t)(r) }
#define ITEMS(l, s, k, a)       { l, s, k, (uint8_t)(a), HMI_SET, REQ_ANY }
#define ITEMSR(l, s, k, a, r)   { l, s, k, (uint8_t)(a), HMI_SET, (uint8_t)(r) }

/* ------------------------------------------------------------------ 메뉴 */

static const sh_entry_t R_RADIO[] = {
    ITEM("Band",      "Receive band",   SH_OPT, RM_BAND),
    ITEM("Mode",      "AM / FM / LSB / USB", SH_OPT, RM_MODE),
    ITEM("Step",      "Tuning step",    SH_OPT, RM_STEP),
    ITEM("Bandwidth", "IF filter",      SH_OPT, RM_BW),
    ITEMR("BFO",      "SSB offset",     SH_OPT, RM_BFO, REQ_SSB),
    ITEM("AGC",       "Automatic gain", SH_OPT, RM_AGC),
};

static const sh_entry_t R_TUNE[] = {
    ITEM("Seek",      "Search next station", SH_ACT, RM_SEEK),
    ITEM("Scan",      "Spectrum scan of the band", SH_ACT, RM_SCAN),
    ITEMR("ATS",      "Auto store FM stations", SH_ACT, RM_ATS, REQ_FM),
    ITEM("ATS list",  "Found stations", SH_PAGE, PG_ATS),
};

static const sh_entry_t R_AUDIO[] = {
    ITEM("Volume",    "Speaker level",  SH_VOL, 0),
    ITEM("AGC",       "Automatic gain", SH_OPT, RM_AGC),
    ITEMR("AVC",      "AM/SSB max gain", SH_OPT, RM_AVC, REQ_AM),
    ITEMSR("Soft mute", "AM/SSB mute depth", SH_OPT, RM_SOFTMUTE, REQ_AM),
    ITEMR("Line filter", "AM audio filter", SH_TGL, TG_LINEFLT, REQ_AM),
    ITEM("Squelch",   "RSSI / SNR mute", SH_OPT, RM_SQUELCH),
};

static const sh_entry_t R_DISPLAY[] = {
    ITEM("Brightness", "Backlight level", SH_BRT, 0),
    ITEMSR("Auto brightness", "Follow local time", SH_TGL, TG_AUTOBRT, REQ_ANY),
    ITEMSR("Theme",   "Colour palette", SH_OPT, ST_THEME, REQ_ANY),
    ITEMR("Animations", "Menu motion", SH_ANIM, 0, REQ_ANY),
    ITEMSR("Screen off", "Idle display timeout", SH_OPT, ST_SCREEN, REQ_ANY),
    ITEMSR("Bottom bar", "Signal panel mode", SH_OPT, ST_SIGVIEW, REQ_ANY),
    ITEMSR("Signal rate", "RSQ refresh", SH_OPT, ST_SIGDBG, REQ_ANY),
};

static const sh_entry_t R_NET[] = {
    ITEM("Wi-Fi",     "Access point / station", SH_PAGE, PG_WIFI),
    ITEM("Scan",      "Nearby networks", SH_PAGE, PG_WIFI),
};

static const sh_entry_t R_BLE[] = {
    ITEMSR("Bluetooth", "Companion link", SH_TGL, TG_BLE, REQ_ANY),
    ITEMSR("Paired reset", "Forget paired devices", SH_PAGE, PG_BLERST, REQ_ANY),
};

static const sh_entry_t R_PRESET[] = {
    ITEM("Store station", "Save current frequency", SH_STORE, 0),
    ITEM("Favorites",  "Saved presets", SH_PAGE, PG_FAV),
    ITEM("ATS list",   "Auto stored stations", SH_PAGE, PG_ATS),
};

static const sh_entry_t R_TOOLS[] = {
    ITEM("EiBi",      "Shortwave schedule", SH_PAGE, PG_EIBI),
    ITEM("Splash",    "Startup screen", SH_PAGE, PG_SPLASH),
    ITEM("Quick menu", "Popup actions", SH_PAGE, PG_QSET),
    ITEM("About",     "Version and build", SH_PAGE, PG_ABOUT),
};

static const sh_entry_t R_SYSTEM[] = {
    ITEM("Battery",   "Status battery view", SH_OPT, ST_BATT),
    ITEM("CPU",       "Core clock", SH_OPT, ST_CPU),
    ITEM("Time",      "Set clock", SH_PAGE, PG_TIME),
    ITEM("UTC offset", "Local time zone", SH_OPT, ST_UTC),
    ITEM("Unit",      "MHz / kHz", SH_OPT, ST_UNIT),
    ITEM("Power save", "Lower clock and light", SH_TGL, TG_PSAVE),
};

static const sh_entry_t R_DECODE[] = {
    ITEM("Decoder",   "CW / RTTY / SSTV", SH_PAGE, PG_DECODE),
};

static const sh_entry_t R_CLOCK[] = {
    ITEM("Clock",     "Large clock display", SH_PAGE, PG_CLOCK),
};

static const sh_entry_t R_WEATHER[] = {
    ITEM("Weather",   "Forecast for your place", SH_PAGE, PG_WEATHER),
};

#define CAT(l, ic, arr) { l, NULL, ic, 0, (uint8_t)(sizeof(arr) / sizeof(arr[0])), arr }
#define CATS(l, t, ic, arr) { l, t, ic, 0, (uint8_t)(sizeof(arr) / sizeof(arr[0])), arr }

/* 최상위 5x2 그리드: 10개 + 2번째 페이지(시계/날씨) */
static const sh_cat_t s_cats[] = {
    CAT("Radio",   0, R_RADIO),
    CAT("Tune",    1, R_TUNE),
    CAT("Audio",   2, R_AUDIO),
    CAT("Display", 3, R_DISPLAY),
    CAT("Network", 4, R_NET),
    CATS("Bluetooth", "BT", 5, R_BLE),
    CAT("Presets", 6, R_PRESET),
    CAT("Tools",   7, R_TOOLS),
    CAT("System",  8, R_SYSTEM),
    CAT("Decode",  9, R_DECODE),
    CAT("Clock",  10, R_CLOCK),
    CAT("Weather", 11, R_WEATHER),
};
#define CAT_COUNT ((int)(sizeof(s_cats) / sizeof(s_cats[0])))
#define GRID_COLS 5
#define GRID_ROWS 2
#define GRID_PER  (GRID_COLS * GRID_ROWS)

/* ---------------------------------------------------------------- 상태 */

static int s_level;       /* 0 = 그리드, 1 = 카테고리 */
static int s_grid_cur;
static int s_cat;
static int s_cur;

#define CAT_ROWS 4

/* ------------------------------------------------------------- 애니메이션 */

static uint8_t  s_anim_kind;
static uint8_t  s_anim_step;
static uint32_t s_anim_t0;

void anim_begin(int kind)
{
    if (!s_anim_on) {
        s_anim_kind = ANIM_NONE;
        return;
    }
    s_anim_kind = (uint8_t)kind;
    s_anim_step = 0;
    /* 첫 프레임은 다음 틱(10~20ms 뒤)에 바로 그린다 */
    s_anim_t0 = now_ms() - 70u;
}

bool anim_busy(void)
{
    return s_anim_kind != ANIM_NONE;
}

void anim_cancel(void)
{
    s_anim_kind = ANIM_NONE;
    s_anim_step = 0;
}

/* 0.0 ~ 1.0 진행률 (ANIM_FORWARD / ANIM_BACK: 3단계, POPUP: 3단계) */
static float anim_progress(void)
{
    if (s_anim_step == 0) {
        return 0.35f;
    }
    if (s_anim_step == 1) {
        return 0.70f;
    }
    return 1.0f;
}

static void shell_draw_body(bool clear_bg, int dx);
static void quick_draw_body(bool clear_bg, int dy);

void anim_tick(uint32_t now)
{
    if (s_anim_kind == ANIM_NONE) {
        return;
    }
    if ((uint32_t)(now - s_anim_t0) < 70u) {
        return;
    }
    s_anim_t0 = now;

    float p = anim_progress();
    if (s_anim_kind == ANIM_POPUP) {
        /* 패널은 제자리, 아래에서 위로 드러난다 (잔상 없음) */
        int h = UI_H;
        int reveal = (int)(p * (float)(h - 4));
        if (reveal < 1) {
            reveal = 1;
        }
        int y0 = h - reveal;
        display_set_clip(0, (int16_t)y0, UI_W, (uint16_t)(h - y0));
        quick_draw_body(false, 0);
        display_clear_clip();
        s_anim_step++;
        if (s_anim_step >= 3) {
            s_anim_kind = ANIM_NONE;
            quick_draw();
        }
        display_flush();
        return;
    }

    int x0;
    int dx;
    if (s_anim_kind == ANIM_FORWARD) {
        dx = (int)((1.0f - p) * UI_W);
        x0 = dx;
    } else {
        dx = -(int)((1.0f - p) * UI_W);
        x0 = 0;
    }
    int w = UI_W - x0;
    if (w <= 0) {
        w = 1;
    }
    display_set_clip((int16_t)x0, 0, (uint16_t)w, UI_H);
    shell_draw_body(false, dx);
    display_clear_clip();

    s_anim_step++;
    if (s_anim_step >= 3) {
        s_anim_kind = ANIM_NONE;
        shell_redraw();
    } else {
        display_flush();
    }
}

/* ------------------------------------------------------------------ 값 */

static bool entry_visible(const sh_entry_t *e)
{
    switch (e->req) {
    case REQ_FM:  return s_ui.mode == RADIO_MODE_FM;
    case REQ_AM:  return s_ui.mode == RADIO_MODE_AM;
    case REQ_SSB: return band_is_ssb(s_ui.mode);
    default:      return true;
    }
}

static int cat_visible_count(int cat)
{
    const sh_cat_t *c = &s_cats[cat];
    int n = 0;
    for (int i = 0; i < c->count; ++i) {
        if (entry_visible(&c->items[i])) {
            ++n;
        }
    }
    return n;
}

static const sh_entry_t *cat_item(int cat, int idx)
{
    const sh_cat_t *c = &s_cats[cat];
    int n = 0;
    for (int i = 0; i < c->count; ++i) {
        if (!entry_visible(&c->items[i])) {
            continue;
        }
        if (n == idx) {
            return &c->items[i];
        }
        ++n;
    }
    return NULL;
}

/* 토글 스위치 상태 */
static bool entry_toggle_on(const sh_entry_t *e)
{
    switch (e->kind) {
    case SH_ANIM: return s_anim_on;
    case SH_TGL:
        switch (e->arg) {
        case TG_RDS:     return s_rds_on;
        case TG_STEREO:  return !s_stereo_force;
        case TG_DEEMPH:  return s_deemph_75;
        case TG_LINEFLT: return radio_am_line_filter();
        case TG_BLE:     return s_ble_on;
        case TG_PSAVE:   return s_power_save;
        case TG_AUTOBRT: return s_auto_bright;
        }
        break;
    default:
        break;
    }
    return false;
}

static bool entry_is_toggle(const sh_entry_t *e)
{
    if (e->kind == SH_ANIM) {
        return true;
    }
    if (e->kind != SH_TGL) {
        return false;
    }
    /* AM 전용 항목은 목록으로 (값 표시) */
    if (e->arg == TG_LINEFLT) {
        return false;
    }
    return true;
}

/* 실제 값 문자열 */
static const char *entry_value(const sh_entry_t *e, char *buf, size_t n)
{
    buf[0] = '\0';
    switch (e->kind) {
    case SH_OPT:
        if (e->page == HMI_SET) {
            snprintf(buf, n, "%s", s_sbuf[e->arg]);
        } else {
            snprintf(buf, n, "%s", s_rbuf[e->arg]);
        }
        break;
    case SH_VOL:
        snprintf(buf, n, "%u", (unsigned)audio_get_volume());
        break;
    case SH_BRT:
        if (s_auto_bright) {
            snprintf(buf, n, "AUTO");
        } else {
            snprintf(buf, n, "%u%%", (unsigned)s_brightness);
        }
        break;
    case SH_ANIM:
        snprintf(buf, n, "%s", s_anim_on ? "ON" : "OFF");
        break;
    case SH_TGL:
        if (e->arg == TG_LINEFLT) {
            snprintf(buf, n, "%s", radio_am_line_filter() ? "ON" : "OFF");
        } else if (e->arg == TG_DEEMPH) {
            snprintf(buf, n, "%s", s_deemph_75 ? "75us" : "50us");
        } else if (e->arg == TG_AUTOBRT) {
            snprintf(buf, n, "%s", s_auto_bright ? "ON" : "OFF");
        } else {
            snprintf(buf, n, "%s", entry_toggle_on(e) ? "ON" : "OFF");
        }
        break;
    case SH_PAGE:
        if (e->arg == PG_WIFI) {
            snprintf(buf, n, "%s",
                     (s_wifi_mode == 1) ? "AP" :
                     (s_wifi_mode == 2) ? "STA" : "OFF");
        } else if (e->arg == PG_BLERST) {
            snprintf(buf, n, "%s",
                     (s_ble_state == 2) ? "LINKED" : "IDLE");
        } else if (e->arg == PG_FAV) {
            int filled = 0;
            for (int i = 0; i < STORAGE_PRESET_SLOTS; ++i) {
                if (s_presets.slot[i].freq_hz != 0) {
                    ++filled;
                }
            }
            snprintf(buf, n, "%d", filled);
        } else if (e->arg == PG_ATS) {
            snprintf(buf, n, "%u", (unsigned)s_ats_list.count);
        }
        break;
    default:
        break;
    }
    return buf;
}

/* -------------------------------------------------------------- 아이콘 */

static void icon_circle(int cx, int cy, int r, uint16_t col)
{
    display_fill_round_rect((int16_t)(cx - r), (int16_t)(cy - r),
                            (uint16_t)(r * 2), (uint16_t)(r * 2),
                            (uint16_t)r, col);
}

static void icon_ring(int cx, int cy, int r, uint16_t col)
{
    display_draw_round_rect((int16_t)(cx - r), (int16_t)(cy - r),
                            (uint16_t)(r * 2), (uint16_t)(r * 2),
                            (uint16_t)r, col);
}

/* 작은 아이콘 세트 (선/사각/원만 사용) */
static void sh_icon(int id, int cx, int cy, uint16_t col)
{
    switch (id) {
    case 0: { /* Radio: antenna mast + waves */
        display_fill_rect((int16_t)cx, (int16_t)(cy - 8), 2, 13, col);
        display_draw_line((int16_t)(cx - 6), (int16_t)(cy + 6),
                          (int16_t)(cx + 7), (int16_t)(cy + 6), col);
        display_draw_line((int16_t)(cx + 4), (int16_t)(cy - 7),
                          (int16_t)(cx + 8), (int16_t)(cy - 10), col);
        display_draw_line((int16_t)(cx + 4), (int16_t)(cy - 3),
                          (int16_t)(cx + 9), (int16_t)(cy - 3), col);
        break;
    }
    case 1: { /* Tune: dial with needle */
        icon_ring(cx, cy, 8, col);
        display_draw_line((int16_t)cx, (int16_t)cy,
                          (int16_t)(cx + 5), (int16_t)(cy - 5), col);
        display_fill_rect((int16_t)(cx - 1), (int16_t)(cy - 1), 3, 3, col);
        break;
    }
    case 2: { /* Audio: speaker */
        display_fill_rect((int16_t)(cx - 8), (int16_t)(cy - 3), 5, 7, col);
        display_draw_line((int16_t)(cx - 3), (int16_t)(cy - 3),
                          (int16_t)(cx + 2), (int16_t)(cy - 8), col);
        display_draw_line((int16_t)(cx + 2), (int16_t)(cy - 8),
                          (int16_t)(cx + 2), (int16_t)(cy + 8), col);
        display_draw_line((int16_t)(cx - 3), (int16_t)(cy + 3),
                          (int16_t)(cx + 2), (int16_t)(cy + 8), col);
        display_draw_line((int16_t)(cx + 6), (int16_t)(cy - 4),
                          (int16_t)(cx + 6), (int16_t)(cy + 3), col);
        break;
    }
    case 3: { /* Display: brightness */
        icon_circle(cx, cy, 4, col);
        for (int i = 0; i < 4; ++i) {
            static const int dx[4] = { 0, 0, -8, 8 };
            static const int dy[4] = { -8, 8, 0, 0 };
            display_fill_rect((int16_t)(cx + dx[i] - 1),
                              (int16_t)(cy + dy[i] - 1), 2, 2, col);
        }
        display_draw_line((int16_t)(cx - 6), (int16_t)(cy - 6),
                          (int16_t)(cx - 4), (int16_t)(cy - 4), col);
        display_draw_line((int16_t)(cx + 6), (int16_t)(cy + 6),
                          (int16_t)(cx + 4), (int16_t)(cy + 4), col);
        display_draw_line((int16_t)(cx + 6), (int16_t)(cy - 6),
                          (int16_t)(cx + 4), (int16_t)(cy - 4), col);
        display_draw_line((int16_t)(cx - 6), (int16_t)(cy + 6),
                          (int16_t)(cx - 4), (int16_t)(cy + 4), col);
        break;
    }
    case 4: { /* Network: wifi arcs */
        display_fill_rect((int16_t)(cx - 1), (int16_t)(cy + 4), 3, 3, col);
        for (int i = 0; i < 3; ++i) {
            int r = 4 + i * 3;
            display_draw_line((int16_t)(cx - r), (int16_t)(cy + 2 - 0),
                              (int16_t)(cx - r / 2), (int16_t)(cy - r / 2),
                              col);
            display_draw_line((int16_t)(cx + r), (int16_t)(cy + 2),
                              (int16_t)(cx + r / 2), (int16_t)(cy - r / 2),
                              col);
        }
        break;
    }
    case 5: { /* Bluetooth */
        display_fill_rect((int16_t)cx, (int16_t)(cy - 8), 2, 16, col);
        display_draw_line((int16_t)cx, (int16_t)(cy - 8),
                          (int16_t)(cx + 5), (int16_t)(cy - 3), col);
        display_draw_line((int16_t)(cx + 5), (int16_t)(cy - 3),
                          (int16_t)(cx - 4), (int16_t)(cy + 4), col);
        display_draw_line((int16_t)cx, (int16_t)(cy + 8),
                          (int16_t)(cx + 5), (int16_t)(cy + 3), col);
        display_draw_line((int16_t)(cx + 5), (int16_t)(cy + 3),
                          (int16_t)(cx - 4), (int16_t)(cy - 4), col);
        break;
    }
    case 6: { /* Presets: star */
        display_draw_line((int16_t)cx, (int16_t)(cy - 8),
                          (int16_t)(cx + 2), (int16_t)(cy - 2), col);
        display_draw_line((int16_t)(cx + 2), (int16_t)(cy - 2),
                          (int16_t)(cx + 8), (int16_t)(cy - 2), col);
        display_draw_line((int16_t)(cx + 8), (int16_t)(cy - 2),
                          (int16_t)(cx + 3), (int16_t)(cy + 2), col);
        display_draw_line((int16_t)(cx + 3), (int16_t)(cy + 2),
                          (int16_t)(cx + 5), (int16_t)(cy + 8), col);
        display_draw_line((int16_t)(cx + 5), (int16_t)(cy + 8),
                          (int16_t)cx, (int16_t)(cy + 4), col);
        display_draw_line((int16_t)cx, (int16_t)(cy + 4),
                          (int16_t)(cx - 5), (int16_t)(cy + 8), col);
        display_draw_line((int16_t)(cx - 5), (int16_t)(cy + 8),
                          (int16_t)(cx - 3), (int16_t)(cy + 2), col);
        display_draw_line((int16_t)(cx - 3), (int16_t)(cy + 2),
                          (int16_t)(cx - 8), (int16_t)(cy - 2), col);
        display_draw_line((int16_t)(cx - 8), (int16_t)(cy - 2),
                          (int16_t)(cx - 2), (int16_t)(cy - 2), col);
        display_draw_line((int16_t)(cx - 2), (int16_t)(cy - 2),
                          (int16_t)cx, (int16_t)(cy - 8), col);
        break;
    }
    case 7: { /* Tools: wrench-ish bars */
        display_fill_rect((int16_t)(cx - 7), (int16_t)(cy - 6), 4, 12, col);
        display_fill_rect((int16_t)(cx + 3), (int16_t)(cy - 6), 4, 12, col);
        display_fill_round_rect((int16_t)(cx - 3), (int16_t)(cy - 7), 6, 6,
                                3, col);
        display_fill_rect((int16_t)(cx - 1), (int16_t)(cy - 1), 2, 9, col);
        break;
    }
    case 8: { /* System: gear */
        icon_ring(cx, cy, 6, col);
        display_fill_rect((int16_t)(cx - 1), (int16_t)(cy - 9), 3, 4, col);
        display_fill_rect((int16_t)(cx - 1), (int16_t)(cy + 6), 3, 4, col);
        display_fill_rect((int16_t)(cx - 9), (int16_t)(cy - 1), 4, 3, col);
        display_fill_rect((int16_t)(cx + 6), (int16_t)(cy - 1), 4, 3, col);
        icon_circle(cx, cy, 2, col);
        break;
    }
    case 9: { /* Decode: waveform */
        static const uint8_t h[7] = { 6, 12, 4, 16, 8, 12, 5 };
        for (int i = 0; i < 7; ++i) {
            display_fill_rect((int16_t)(cx - 7 + i * 2),
                              (int16_t)(cy - h[i] / 2), 1, h[i], col);
        }
        break;
    }
    case 10: { /* Clock */
        icon_ring(cx, cy, 8, col);
        display_draw_line((int16_t)cx, (int16_t)cy,
                          (int16_t)cx, (int16_t)(cy - 5), col);
        display_draw_line((int16_t)cx, (int16_t)cy,
                          (int16_t)(cx + 4), (int16_t)(cy + 2), col);
        break;
    }
    case 13: { /* List */
        for (int i = 0; i < 3; ++i) {
            int y = cy - 6 + i * 6;
            display_fill_rect((int16_t)(cx - 8), (int16_t)y, 16, 2, col);
        }
        break;
    }
    case 12: { /* Power */
        icon_ring(cx, cy, 7, col);
        display_fill_rect((int16_t)(cx - 1), (int16_t)(cy - 10), 3, 9, col);
        break;
    }
    case 11: { /* Weather: sun + cloud line */
        icon_circle((int16_t)(cx - 3), (int16_t)(cy - 3), 4, col);
        display_fill_round_rect((int16_t)(cx - 5), (int16_t)(cy + 1), 14, 7,
                                3, col);
        break;
    }
    default:
        icon_circle(cx, cy, 5, col);
        break;
    }
}

/* 작은 퀵 아이콘 (18px 박스) */
static void quick_icon(int qa, int cx, int cy, uint16_t col)
{
    switch (qa) {
    case QA_VOLUME:   sh_icon(2, cx, cy, col); break;
    case QA_ATS_LIST: sh_icon(13, cx, cy, col); break;
    case QA_FAVORITES:sh_icon(6, cx, cy, col); break;
    case QA_SCREEN_OFF: sh_icon(12, cx, cy, col); break;
    case QA_SEEK:     sh_icon(1, cx, cy, col); break;
    case QA_SCAN:     sh_icon(9, cx, cy, col); break;
    case QA_ATS_RUN:  sh_icon(0, cx, cy, col); break;
    case QA_RDS:      sh_icon(9, cx, cy, col); break;
    case QA_STEREO:   sh_icon(2, cx, cy, col); break;
    case QA_BAND:     sh_icon(0, cx, cy, col); break;
    case QA_STEP:     sh_icon(1, cx, cy, col); break;
    case QA_BW:       sh_icon(1, cx, cy, col); break;
    case QA_SETTINGS: sh_icon(8, cx, cy, col); break;
    default:          icon_circle(cx, cy, 4, col); break;
    }
}

/* ------------------------------------------------------------ 헤더/공통 */

static void shell_header(const char *title, int page, int pages)
{
    char buf[24];
    display_fill_rect(0, 0, UI_W, 22, UI_BG);
    if (title && title[0]) {
        display_draw_text(10, 4, title, DISPLAY_FONT_SMALL, UI_FG, UI_BG,
                          DISPLAY_DATUM_TL);
    } else if (s_ui.clock[0]) {
        display_draw_text(10, 6, s_ui.clock, DISPLAY_FONT_TINY, UI_MUTED,
                          UI_BG, DISPLAY_DATUM_TL);
    }
    if (pages > 1) {
        snprintf(buf, sizeof(buf), "%d/%d", page + 1, pages);
        display_draw_text(UI_W - 10, 8, buf, DISPLAY_FONT_TINY, UI_ACC_HI,
                          UI_BG, DISPLAY_DATUM_TR);
    }
}

static void page_dots(int count, int cur, int y)
{
    if (count < 2) {
        return;
    }
    int dw = 6;
    int gap = 5;
    int total = count * dw + (count - 1) * gap;
    int x = (UI_W - total) / 2;
    for (int i = 0; i < count; ++i) {
        display_fill_round_rect((int16_t)(x + i * (dw + gap)), (int16_t)y,
                                (uint16_t)dw, 3, 1,
                                (i == cur) ? UI_ACC : UI_LINE);
    }
}

static void draw_chevron(int x, int y, uint16_t col)
{
    display_draw_line((int16_t)x, (int16_t)y, (int16_t)(x + 4),
                      (int16_t)(y + 4), col);
    display_draw_line((int16_t)(x + 4), (int16_t)(y + 4), (int16_t)x,
                      (int16_t)(y + 8), col);
}

static void draw_switch(int x, int y, bool on, uint16_t bg)
{
    uint16_t track = on ? UI_OK : UI_TRACK;
    display_fill_round_rect((int16_t)x, (int16_t)y, 32, 16, 8, track);
    int kx = on ? (x + 16) : (x + 2);
    display_fill_round_rect((int16_t)kx, (int16_t)(y + 2), 12, 12, 6,
                            on ? UI_FG : UI_MUTED);
    (void)bg;
}

/* ---------------------------------------------------------------- 그리드 */

static void grid_draw(bool clear_bg, int dx)
{
    if (clear_bg) {
        display_fill_screen(UI_BG);
    }
    int pages = (CAT_COUNT + GRID_PER - 1) / GRID_PER;
    int page = s_grid_cur / GRID_PER;
    shell_header("Settings", page, pages);

    const int tw = 57;
    const int th = 58;
    const int gx = 9;
    const int gy = 28;
    const int gapx = 4;
    const int gapy = 8;

    for (int i = 0; i < GRID_PER; ++i) {
        int idx = page * GRID_PER + i;
        if (idx >= CAT_COUNT) {
            break;
        }
        int col = i % GRID_COLS;
        int row = i / GRID_COLS;
        int x = gx + col * (tw + gapx) + dx;
        int y = gy + row * (th + gapy);
        bool cur = (idx == s_grid_cur);
        uint16_t fill = cur ? UI_HSEL : UI_PANEL;
        display_fill_round_rect((int16_t)x, (int16_t)y, (uint16_t)tw,
                                (uint16_t)th, 12, fill);
        if (cur) {
            display_draw_round_rect((int16_t)x, (int16_t)y, (uint16_t)tw,
                                    (uint16_t)th, 12, UI_ACC);
        }
        sh_icon(s_cats[idx].icon, x + tw / 2, y + 20,
                cur ? UI_ACC_HI : UI_MUTED);
        char lbl[16];
        fit_text(lbl, sizeof(lbl),
                 s_cats[idx].tile ? s_cats[idx].tile : s_cats[idx].label,
                 DISPLAY_FONT_TINY, tw - 6);
        display_draw_text((int16_t)(x + tw / 2), (int16_t)(y + th - 16), lbl,
                          DISPLAY_FONT_TINY, cur ? UI_FG : UI_MUTED, fill,
                          DISPLAY_DATUM_TC);
    }
    page_dots(pages, page, UI_H - 8);
}

/* -------------------------------------------------------------- 카테고리 */

static void cat_draw(bool clear_bg, int dx)
{
    if (clear_bg) {
        display_fill_screen(UI_BG);
    }
    int n = cat_visible_count(s_cat);
    int pages = (n + CAT_ROWS - 1) / CAT_ROWS;
    int page = (n > 0) ? (s_cur / CAT_ROWS) : 0;
    shell_header(s_cats[s_cat].label, page, pages);

    const int rh = 30;
    const int gap = 4;
    const int x0 = 6;
    const int w = UI_W - 12;
    int top = (s_cur / CAT_ROWS) * CAT_ROWS;

    for (int i = 0; i < CAT_ROWS; ++i) {
        int idx = top + i;
        if (idx >= n) {
            break;
        }
        const sh_entry_t *e = cat_item(s_cat, idx);
        if (!e) {
            break;
        }
        int y = 24 + i * (rh + gap);
        bool cur = (idx == s_cur);
        uint16_t fill = cur ? UI_HSEL : UI_PANEL;
        display_fill_round_rect((int16_t)(x0 + dx), (int16_t)y, (uint16_t)w,
                                (uint16_t)rh, 10, fill);
        if (cur) {
            display_draw_round_rect((int16_t)(x0 + dx), (int16_t)y,
                                    (uint16_t)w, (uint16_t)rh, 10, UI_ACC);
        }

        int ix = x0 + dx + 20;
        int iy = y + rh / 2;
        (void)iy;
        sh_icon(s_cats[s_cat].icon, ix, y + 9, cur ? UI_ACC_HI : UI_MUTED);

        char lbl[24];
        fit_text(lbl, sizeof(lbl), e->label, DISPLAY_FONT_SMALL, w - 120);
        display_draw_text((int16_t)(x0 + dx + 38), (int16_t)(y + 2), lbl,
                          DISPLAY_FONT_SMALL, cur ? UI_ACC_HI : UI_FG, fill,
                          DISPLAY_DATUM_TL);
        if (e->sub) {
            char sub[40];
            fit_text(sub, sizeof(sub), e->sub, DISPLAY_FONT_TINY, w - 120);
            display_draw_text((int16_t)(x0 + dx + 38), (int16_t)(y + 18), sub,
                              DISPLAY_FONT_TINY, UI_MUTED, fill,
                              DISPLAY_DATUM_TL);
        }

        int right = x0 + dx + w - 12;
        if (entry_is_toggle(e)) {
            draw_switch(right - 32, y + 7, entry_toggle_on(e), fill);
        } else if (e->kind == SH_OPT || e->kind == SH_VOL ||
                   e->kind == SH_BRT) {
            char v[24];
            entry_value(e, v, sizeof(v));
            display_draw_text((int16_t)right, (int16_t)(y + 7), v,
                              DISPLAY_FONT_SMALL, cur ? UI_FG : UI_MUTED,
                              fill, DISPLAY_DATUM_TR);
        } else if (e->kind == SH_ACT) {
            /* 동작 실행: 화살표 없이 값만 */
        } else if (e->kind == SH_PAGE || e->kind == SH_STORE) {
            char v[24];
            entry_value(e, v, sizeof(v));
            if (v[0]) {
                display_draw_text((int16_t)(right - 10), (int16_t)(y + 7), v,
                                  DISPLAY_FONT_SMALL,
                                  cur ? UI_FG : UI_MUTED, fill,
                                  DISPLAY_DATUM_TR);
            }
            draw_chevron(right, y + 11, cur ? UI_ACC_HI : UI_MUTED);
        } else if (e->kind == SH_TGL) {
            char v[24];
            entry_value(e, v, sizeof(v));
            display_draw_text((int16_t)right, (int16_t)(y + 7), v,
                              DISPLAY_FONT_SMALL, cur ? UI_FG : UI_MUTED,
                              fill, DISPLAY_DATUM_TR);
        }
    }
    page_dots(pages, page, UI_H - 8);
}

/* ---------------------------------------------------------------- 본문 */

static void shell_draw_body(bool clear_bg, int dx)
{
    /* 값 버퍼 갱신 (표시 값은 모두 실제 상태에서 계산) */
    rmenu_build();
    settings_build();
    if (s_level == 0) {
        grid_draw(clear_bg, dx);
    } else {
        cat_draw(clear_bg, dx);
    }
}

void shell_redraw(void)
{
    anim_cancel();
    shell_draw_body(true, 0);
}

void shell_draw(void)
{
    anim_cancel();
    shell_draw_body(true, 0);
}

/* ------------------------------------------------------------- 이동/선택 */

static int grid_count(void)
{
    return CAT_COUNT;
}

void shell_move(int d)
{
    anim_cancel();
    if (s_level == 0) {
        int n = grid_count();
        s_grid_cur = (s_grid_cur + d + n) % n;
        shell_draw_body(true, 0);
    } else {
        int n = cat_visible_count(s_cat);
        if (n <= 0) {
            return;
        }
        int nc = s_cur + d;
        if (nc < 0) {
            nc = n - 1;
        } else if (nc >= n) {
            nc = 0;
        }
        s_cur = nc;
        cat_draw(true, 0);
    }
}

int shell_cat(void)
{
    return s_cat;
}

int shell_level(void)
{
    return s_level;
}

/* --- 하위 화면 실행 --- */

static void store_current(void)
{
    int slot = -1;
    for (int i = 0; i < STORAGE_PRESET_SLOTS; ++i) {
        if (s_presets.slot[i].freq_hz == 0) {
            slot = i;
            break;
        }
    }
    if (preset_index_for_freq(s_ui.freq_hz, s_ui.band_idx) >= 0) {
        toast("ALREADY SAVED");
    } else if (slot < 0) {
        toast("MEMORY FULL");
    } else {
        s_presets.slot[slot].freq_hz = s_ui.freq_hz;
        s_presets.slot[slot].band = (uint8_t)s_ui.band_idx;
        s_presets.slot[slot].mode = (uint8_t)s_ui.mode;
        if (s_presets.count < slot + 1) {
            s_presets.count = (uint8_t)(slot + 1);
        }
        storage_save_presets(&s_presets);
        mark_change();
        char t[24];
        snprintf(t, sizeof(t), "SAVED P%d", slot + 1);
        toast(t);
    }
    toast_redraw();
    anim_cancel();
    cat_draw(true, 0);
}

static void shell_page_open(int page)
{
    switch (page) {
    case PG_WIFI:    open_wifi_app(); break;
    case PG_TIME:    open_time_set(); break;
    case PG_FAV:     open_favorites(); break;
    case PG_ATS:     open_ats_list(); break;
    case PG_EIBI:    open_eibi_app(); break;
    case PG_SPLASH:  open_splash_app(); break;
    case PG_QSET:    open_quick_cfg(); break;
    case PG_ABOUT:   open_about(); break;
    case PG_DECODE:  app_open_decode(); break;
    case PG_CLOCK:   app_open_clock(); break;
    case PG_WEATHER: app_open_weather(); break;
    case PG_BLERST:  open_ble_rst_confirm(); break;
    default: break;
    }
}

static void entry_activate(const sh_entry_t *e)
{
    switch (e->kind) {
    case SH_OPT:
        options_open(e->page, e->arg);
        break;
    case SH_VOL:
        open_volume(true);
        break;
    case SH_BRT:
        open_brightness();
        break;
    case SH_ANIM:
        s_anim_on = !s_anim_on;
        mark_change();
        anim_cancel();
        cat_draw(true, 0);
        break;
    case SH_TGL:
        switch (e->arg) {
        case TG_RDS:
            opt_apply(HMI_MENU, RM_RDS, s_rds_on ? 1 : 0);
            break;
        case TG_STEREO:
            opt_apply(HMI_MENU, RM_STEREO, s_stereo_force ? 0 : 1);
            break;
        case TG_DEEMPH:
            opt_apply(HMI_MENU, RM_DEEMPH, s_deemph_75 ? 0 : 1);
            break;
        case TG_LINEFLT:
            opt_apply(HMI_MENU, RM_LINEFLT, radio_am_line_filter() ? 1 : 0);
            break;
        case TG_BLE:
            opt_apply(HMI_SET, ST_BLUETOOTH, s_ble_on ? 1 : 0);
            break;
        case TG_PSAVE:
            opt_apply(HMI_SET, ST_POWERSAVE, s_power_save ? 1 : 0);
            break;
        case TG_AUTOBRT:
            s_auto_bright = !s_auto_bright;
            brightness_apply();
            mark_change();
            break;
        }
        anim_cancel();
        cat_draw(true, 0);
        break;
    case SH_ACT:
        menu_action_id(e->arg);
        break;
    case SH_STORE:
        store_current();
        break;
    case SH_PAGE:
        shell_page_open(e->arg);
        break;
    default:
        break;
    }
}

void shell_press(bool long_press)
{
    if (long_press) {
        anim_cancel();
        if (s_level == 0) {
            page_radio();
            return;
        }
        s_level = 0;
        if (s_anim_on) {
            anim_begin(ANIM_BACK);
        } else {
            shell_draw_body(true, 0);
        }
        return;
    }
    if (s_level == 0) {
        s_cat = s_grid_cur;
        int n = cat_visible_count(s_cat);
        s_cur = 0;
        s_level = 1;
        s_nav_ms = now_ms();
        if (n <= 0) {
            s_level = 0;
            return;
        }
        if (s_anim_on) {
            anim_begin(ANIM_FORWARD);
        } else {
            shell_draw_body(true, 0);
        }
        return;
    }
    const sh_entry_t *e = cat_item(s_cat, s_cur);
    if (e) {
        entry_activate(e);
    }
}

/* --------------------------------------------------------------- 열기 */

void shell_open(void)
{
    s_level = 0;
    s_grid_cur = 0;
    s_nav_ms = now_ms();
    s_hmi = HMI_MENU;
    s_toast[0] = '\0';
    if (s_anim_on) {
        anim_begin(ANIM_FORWARD);
    } else {
        shell_draw_body(true, 0);
    }
}

void shell_open_cat(int cat)
{
    if (cat < 0 || cat >= CAT_COUNT) {
        shell_open();
        return;
    }
    s_cat = cat;
    s_cur = 0;
    s_level = 1;
    s_nav_ms = now_ms();
    s_hmi = HMI_MENU;
    s_toast[0] = '\0';
    shell_draw_body(true, 0);
}

/* ---------------------------------------------------------------- 퀵 팝업 */

static uint8_t s_quick_list[QUICK_MAX];
static int s_quick_n;
static int s_quick_cur;

static void quick_build_list(void)
{
    s_quick_n = quick_build(s_quick_list);
    if (s_quick_cur >= s_quick_n) {
        s_quick_cur = 0;
    }
}

void quick_open(void)
{
    s_quick_cur = 0;
    s_nav_ms = now_ms();
    s_hmi = HMI_QUICK;
    s_input_lock = now_ms() + 250;
    ui_draw_all(&s_ui);
    anim_begin(ANIM_POPUP);
    quick_build_list();
    quick_draw();
}

static void quick_draw_body(bool clear_bg, int dy)
{
    quick_build_list();
    if (clear_bg) {
        ui_draw_all(&s_ui);
    }
    const int px = 6;
    const int py = 4 + dy;
    const int pw = UI_W - 12;
    const int ph = 162;
    display_fill_round_rect((int16_t)px, (int16_t)py, (uint16_t)pw,
                            (uint16_t)ph, 16, UI_PANEL);
    display_draw_round_rect((int16_t)px, (int16_t)py, (uint16_t)pw,
                            (uint16_t)ph, 16, UI_LINE);

    display_draw_text((int16_t)(px + 14), (int16_t)(py + 8), "QUICK",
                      DISPLAY_FONT_TINY, UI_ACC_HI, UI_PANEL,
                      DISPLAY_DATUM_TL);
    char buf[24];
    snprintf(buf, sizeof(buf), "%d/%d", s_quick_cur + 1,
             s_quick_n > 0 ? s_quick_n : 1);
    display_draw_text((int16_t)(px + pw - 14), (int16_t)(py + 8), buf,
                      DISPLAY_FONT_TINY, UI_MUTED, UI_PANEL,
                      DISPLAY_DATUM_TR);

    const int tw = 90;
    const int th = 56;
    const int gapx = 8;
    const int gapy = 8;
    const int gx = px + 14;
    const int gy = py + 28;

    for (int i = 0; i < QUICK_MAX; ++i) {
        int col = i % 3;
        int row = i / 3;
        int x = gx + col * (tw + gapx);
        int y = gy + row * (th + gapy);
        bool has = (i < s_quick_n);
        if (!has) {
            continue;
        }
        bool cur = (i == s_quick_cur);
        uint16_t fill = cur ? UI_HSEL : UI_CELL;
        display_fill_round_rect((int16_t)x, (int16_t)y, (uint16_t)tw,
                                (uint16_t)th, 10, fill);
        if (cur) {
            display_draw_round_rect((int16_t)x, (int16_t)y, (uint16_t)tw,
                                    (uint16_t)th, 10, UI_ACC);
        }
        int qa = s_quick_list[i];
        quick_icon(qa, x + tw / 2, y + 16, cur ? UI_ACC_HI : UI_MUTED);
        char lbl[16];
        fit_text(lbl, sizeof(lbl), QA_LABELS[qa], DISPLAY_FONT_TINY, tw - 8);
        display_draw_text((int16_t)(x + tw / 2), (int16_t)(y + th - 14), lbl,
                          DISPLAY_FONT_TINY, cur ? UI_FG : UI_MUTED, fill,
                          DISPLAY_DATUM_TC);
    }
}

void quick_draw(void)
{
    quick_draw_body(true, 0);
}

void quick_move(int d)
{
    anim_cancel();
    quick_build_list();
    if (s_quick_n <= 0) {
        return;
    }
    s_quick_cur = (s_quick_cur + d + s_quick_n) % s_quick_n;
    quick_draw_body(false, 0);
}

void quick_press(bool long_press)
{
    anim_cancel();
    if (long_press) {
        s_hmi = HMI_TUNE;
        s_nav_ms = now_ms();
        ui_draw_all(&s_ui);
        return;
    }
    quick_build_list();
    if (s_quick_n > 0 && s_quick_cur < s_quick_n) {
        quick_exec(s_quick_list[s_quick_cur]);
    }
}

/* --------------------------------------------------- 레벨 슬라이더 */

void slider_volume_draw(const ui_state_t *s)
{
    ui_draw_all(s);

    const int x = 250;
    const int y = 16;
    const int w = 58;
    const int h = 138;
    display_fill_round_rect((int16_t)x, (int16_t)y, (uint16_t)w, (uint16_t)h,
                            18, UI_PANEL);
    display_draw_round_rect((int16_t)x, (int16_t)y, (uint16_t)w, (uint16_t)h,
                            18, UI_LINE);

    /* 스피커 아이콘 (아래) */
    sh_icon(2, x + w / 2, y + h - 20, UI_MUTED);

    const int tx = x + (w - 14) / 2;
    const int ty = y + 14;
    const int tw = 14;
    const int th = h - 52;
    display_fill_round_rect((int16_t)tx, (int16_t)ty, (uint16_t)tw,
                            (uint16_t)th, 7, UI_TRACK);
    int vol = s->volume;
    if (vol < 0) { vol = 0; }
    if (vol > 63) { vol = 63; }
    int fh = (th - 4) * vol / 63;
    if (fh > 0) {
        display_fill_round_rect((int16_t)(tx + 2),
                                (int16_t)(ty + th - 2 - fh),
                                (uint16_t)(tw - 4), (uint16_t)fh, 5,
                                UI_ACC_HI);
    }
    /* 손잡이 */
    int ky = ty + th - 2 - fh - 5;
    if (ky < ty - 2) {
        ky = ty - 2;
    }
    display_fill_round_rect((int16_t)(x + (w - 34) / 2), (int16_t)ky, 34, 7,
                            3, UI_FG);

    char buf[8];
    snprintf(buf, sizeof(buf), "%u", (unsigned)vol);
    display_draw_text((int16_t)(x + w / 2), (int16_t)(y + h - 42), buf,
                      DISPLAY_FONT_TINY, UI_FG, UI_PANEL, DISPLAY_DATUM_TC);
}

void slider_bright_draw(void)
{
    ui_draw_all(&s_ui);

    const int w = 292;
    const int h = 56;
    const int x = (UI_W - w) / 2;
    const int y = (UI_H - h) / 2;
    display_fill_round_rect((int16_t)x, (int16_t)y, (uint16_t)w, (uint16_t)h,
                            18, UI_PANEL);
    display_draw_round_rect((int16_t)x, (int16_t)y, (uint16_t)w, (uint16_t)h,
                            18, UI_LINE);

    sh_icon(3, x + 24, y + h / 2, UI_MUTED);

    const int tx = x + 44;
    const int ty = y + h / 2 - 6;
    const int tw = w - 100;
    const int th = 12;
    display_fill_round_rect((int16_t)tx, (int16_t)ty, (uint16_t)tw,
                            (uint16_t)th, 6, UI_TRACK);
    int lv = s_brightness;
    if (lv < 1) { lv = 1; }
    if (lv > 100) { lv = 100; }
    int fw = (tw - 4) * lv / 100;
    if (fw > 0) {
        display_fill_round_rect((int16_t)(tx + 2), (int16_t)(ty + 2),
                                (uint16_t)fw, (uint16_t)(th - 4), 4,
                                UI_ACC_HI);
    }
    int kx = tx + 2 + fw - 7;
    if (kx < tx - 4) { kx = tx - 4; }
    if (kx > tx + tw - 10) { kx = tx + tw - 10; }
    display_fill_round_rect((int16_t)kx, (int16_t)(ty - 5), 14, 22, 7, UI_FG);

    char buf[16];
    if (s_auto_bright) {
        snprintf(buf, sizeof(buf), "AUTO");
    } else {
        snprintf(buf, sizeof(buf), "%d%%", lv);
    }
    display_draw_text((int16_t)(x + w - 12), (int16_t)(y + h / 2),
                      buf, DISPLAY_FONT_SMALL, UI_FG, UI_PANEL,
                      DISPLAY_DATUM_MR);
}

/* 하위 화면에서 한 단계 돌아오기 (LONG) */
void shell_return(void)
{
    if (s_cat < 0 || s_cat >= CAT_COUNT) {
        shell_open();
        return;
    }
    s_level = 1;
    s_hmi = HMI_MENU;
    s_nav_ms = now_ms();
    s_toast[0] = '\0';
    if (s_anim_on) {
        anim_begin(ANIM_BACK);
    } else {
        shell_draw_body(true, 0);
    }
}

/* 부팅 마지막: 스플래시에서 메인 화면으로 부드럽게 넘어간다.
   (Animations 가 꺼져 있으면 즉시) */
void ui_boot_reveal(void)
{
    if (!s_anim_on) {
        page_radio();
        return;
    }
    for (int i = 1; i <= 3; ++i) {
        int dx = UI_W - (UI_W * i / 3);
        display_set_clip((int16_t)dx, 0, (uint16_t)(UI_W - dx), UI_H);
        ui_draw_all(&s_ui);
        display_clear_clip();
        display_flush();
    }
    page_radio();
}
