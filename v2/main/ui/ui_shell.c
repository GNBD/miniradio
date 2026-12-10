/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * UI shell.
 *   - 5x2 page-turned category grid (Settings top level)
 *   - category pages: rounded card rows with icon, label, subtitle and
 *     the live value / toggle / chevron
 *   - rounded level sliders for volume / brightness (top pill)
 *   - small non-blocking animation engine (ease-out slide)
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
#include "lang.h"
#include "ui_files.h"
#include "ui_addons.h"
#include "ui_lang.h"
#include "addons.h"
#include "ui_icons.h"
#include "ui_dx_icons.h"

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
    SH_BACK,      /* 목록 맨 위: 한 단계 위로 */
    SH_RADIO,     /* 목록 맨 아래: 라디오 화면으로 */
};

enum { REQ_ANY = 0, REQ_FM, REQ_AM, REQ_SSB, REQ_AMSSB };

enum {
    TG_RDS = 0, TG_STEREO, TG_DEEMPH, TG_LINEFLT,
    TG_BLE, TG_PSAVE, TG_AUTOBRT, TG_UNKNOWN, TG_ROOT,
};

enum {
    PG_WIFI = 0, PG_TIME, PG_FAV, PG_ATS, PG_EIBI, PG_SPLASH,
    PG_ABOUT, PG_DECODE, PG_CLOCK, PG_WEATHER, PG_BLERST,
    PG_FILES, PG_FILES_NEW, PG_FILES_REN, PG_FILES_DEL,
    PG_ADDON_SET, PG_LANG, PG_DECODE_CFG,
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
    ITEMR("RDS",      "Radio text data", SH_TGL, TG_RDS, REQ_FM),
    ITEMR("De-emphasis", "FM 50us / 75us", SH_TGL, TG_DEEMPH, REQ_FM),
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
    ITEMR("AVC",      "AM/SSB max gain", SH_OPT, RM_AVC, REQ_AMSSB),
    ITEM("Soft mute", "Mute depth", SH_OPT, RM_SOFTMUTE),
    ITEMR("Line filter", "AM audio filter", SH_TGL, TG_LINEFLT, REQ_AM),
    ITEMR("Hi-Cut",   "FM high cut",   SH_OPT, RM_HICUT, REQ_FM),
    ITEM("Squelch",   "RSSI / SNR mute", SH_OPT, RM_SQUELCH),
};

static const sh_entry_t R_DISPLAY[] = {
    ITEM("Brightness", "Backlight level", SH_BRT, 0),
    ITEMSR("Auto brightness", "Follow local time", SH_TGL, TG_AUTOBRT, REQ_ANY),
    ITEMSR("Theme",   "Colour palette", SH_OPT, ST_THEME, REQ_ANY),
    ITEMR("Animations", "Menu motion", SH_ANIM, 0, REQ_ANY),
    ITEMSR("Screen off", "Idle display timeout", SH_OPT, ST_SCREEN, REQ_ANY),
    /* Bottom bar — 숨김(라디오 메인 화면 렌더는 그대로 둔다).
       설정 값을 되살리려면 아래 줄의 주석을 풀면 된다. */
    /* ITEMSR("Bottom bar", "Signal panel mode", SH_OPT, ST_SIGVIEW, REQ_ANY), */
    ITEMSR("Signal rate", "RSQ refresh", SH_OPT, ST_SIGDBG, REQ_ANY),
};

static const sh_entry_t R_NET[] = {
    ITEM("Wi-Fi",     "Access point / station", SH_PAGE, PG_WIFI),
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

static const sh_entry_t R_FILES[] = {
    ITEM("Browse /flash", "Folders and files", SH_PAGE, PG_FILES),
    ITEM("New folder", "In the current folder", SH_PAGE, PG_FILES_NEW),
    ITEM("Rename", "Pick a file or folder", SH_PAGE, PG_FILES_REN),
    ITEM("Delete", "Remove with confirm", SH_PAGE, PG_FILES_DEL),
};

static const sh_entry_t R_ADDONS[] = {
    /* 실행형 애드온은 Files 에서 .lua 를 골라 바로 실행한다.
       여기에는 실행 정책 설정만 둔다. */
    ITEM("Add-on Settings", "Unknown sources and Root", SH_PAGE, PG_ADDON_SET),
};

static const sh_entry_t R_TOOLS[] = {
    ITEM("EiBi",      "Shortwave schedule", SH_PAGE, PG_EIBI),
    ITEM("About",     "Version and build", SH_PAGE, PG_ABOUT),
};

static const sh_entry_t R_SYSTEM[] = {
    ITEMSR("Battery",   "Status battery view", SH_OPT, ST_BATT, REQ_ANY),
    ITEMSR("CPU",       "Core clock", SH_OPT, ST_CPU, REQ_ANY),
    ITEM("Time",      "Set clock", SH_PAGE, PG_TIME),
    ITEMSR("UTC offset", "Local time zone", SH_OPT, ST_UTC, REQ_ANY),
    ITEMSR("Unit",      "MHz / kHz", SH_OPT, ST_UNIT, REQ_ANY),
    ITEMSR("Language",  "Interface language", SH_PAGE, PG_LANG, REQ_ANY),
    ITEM("Power save", "Lower clock and light", SH_TGL, TG_PSAVE),
};

/* [미완성] 디코더(CW/RTTY/PSK31/SSTV/FT8/FT4/WSPR/JS8/Olivia)는 아직
 * 완성되지 않았다. 소스와 화면은 그대로 두고 메뉴 진입 경로만 숨긴다.
 * 다시 열 때는 아래 두 곳의 주석을 풀면 된다:
 *   - 이 표(R_DECODE)와 s_cats 의 Decode 타일
 *   - shell_press() 의 디코더 타일 분기
 */
#if 0   /* [미완성] decoder entry */
static const sh_entry_t R_DECODE[] = {
    ITEM("Decoder",   "CW / RTTY / SSTV", SH_PAGE, PG_DECODE),
    ITEM("Decode Settings", "Input, save and Wi-Fi", SH_PAGE, PG_DECODE_CFG),
};
#endif  /* [미완성] */

static const sh_entry_t R_CLOCK[] = {
    ITEM("Clock",     "Large clock display", SH_PAGE, PG_CLOCK),
};

static const sh_entry_t R_WEATHER[] = {
    ITEM("Weather",   "Forecast for your place", SH_PAGE, PG_WEATHER),
};

/* ------------------------------------------------ 디코더 타일 (5x2 그리드)
 * Decode 카테고리는 목록이 아니라 메인 메뉴와 같은 타일 그리드로 연다.
 * 6개라 두 번째 줄은 한 칸만 쓰고 나머지는 비워 둔다. */
enum { DX_TILE_CW = 0, DX_TILE_RTTY, DX_TILE_PSK31, DX_TILE_SSTV,
       DX_TILE_FT8, DX_TILE_FT4, DX_TILE_WSPR, DX_TILE_JS8, DX_TILE_OLIVIA,
       DX_TILE_CFG, DX_TILE_COUNT };
/* [미완성] 디코더 타일 페이지 인덱스 — Decode 카테고리를 숨기면서
   진입할 수 없는 경로가 되었다. */
#define CAT_DECODE 9

typedef struct {
    const char *label;
    int         mode;      /* decode_set_mode() 인덱스, -1 = 설정 화면 */
    uint16_t    accent;
} dx_tile_t;

static const dx_tile_t s_dx_tiles[DX_TILE_COUNT] = {
    { "CW",      0, 0x07E0 },
    { "RTTY",    1, 0x07FF },
    { "PSK31",   5, 0x001F },
    { "SSTV",    4, 0xF81F },
    { "FT8",     3, 0xFD20 },
    { "FT4",     2, 0xFD20 },
    { "WSPR",    6, 0x7BEF },
    { "JS8",     7, 0xFFE0 },
    { "Olivia",  8, 0xAFE5 },
    { "Settings", -1, 0xFFFF },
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
    /* [미완성] Decode 타일 — 소스는 유지하고 메뉴에서만 숨긴다.
       CAT("Decode",  9, R_DECODE), */
    CAT("Clock",  10, R_CLOCK),
    CAT("Weather", 11, R_WEATHER),
    CAT("Files",  14, R_FILES),
    CAT("Add-ons", 15, R_ADDONS),
};
#define CAT_COUNT ((int)(sizeof(s_cats) / sizeof(s_cats[0])))
#define GRID_COLS 5
#define GRID_ROWS 2
#define GRID_PER  (GRID_COLS * GRID_ROWS)

/* ---------------------------------------------------------------- 상태 */

static int s_level;       /* 0 = 그리드, 1 = 카테고리, 2 = 디코더 타일 */
static int s_grid_cur;
static int s_dgrid_cur;
static int s_cat;
static int s_cur;

#define CAT_ROWS 4

/* ------------------------------------------------------------- 애니메이션 */

static uint8_t  s_anim_kind;
static uint8_t  s_anim_step;
static uint32_t s_anim_t0;

/* 12프레임 x 14 ms = 168 ms. 눈으로 따라갈 수 있는 길이지만
   엔코더/버튼 입력이 오면 다음 틱에 바로 중단된다. */
#define ANIM_FRAMES    11
#define ANIM_FRAME_MS  14

static int s_shift_y;   /* 세로 슬라이드 오프셋 (애니메이션) */

void anim_begin(int kind)
{
    if (!s_anim_on) {
        s_anim_kind = ANIM_NONE;
        return;
    }
    s_anim_kind = (uint8_t)kind;
    s_anim_step = 0;
    /* 첫 프레임은 다음 틱에 바로 그린다 */
    s_anim_t0 = now_ms() - ANIM_FRAME_MS;
}

bool anim_busy(void)
{
    return s_anim_kind != ANIM_NONE;
}

void anim_cancel(void)
{
    s_anim_kind = ANIM_NONE;
    s_anim_step = 0;
    /* 중간 프레임에서 멈췄을 수 있으므로 슬라이드 오프셋을 반드시 되돌린다
       (안 그러면 이후 모든 그리기가 아래로 밀린다) */
    s_shift_y = 0;
}

/* ease-out cubic (정수 연산: 부동소수 없이 0..1000 스케일) */
static int anim_ease(int t)
{
    int u = 1000 - t;
    int e = 1000 - (u * u * u) / 1000000;
    return e;
}

static void shell_draw_body(bool clear_bg, int dx);

void anim_tick(uint32_t now)
{
    if (s_anim_kind == ANIM_NONE) {
        return;
    }
    /* 메뉴 슬라이드는 설정 화면(HMI_MENU) 전용이다. 그 사이에 다른 화면이
       열렸다면 프레임을 그리지 말고 즉시 끝낸다(아니면 새 화면 위에 메뉴가
       다시 그려진다). */
    if (s_hmi != HMI_MENU) {
        anim_cancel();
        return;
    }
    if ((uint32_t)(now - s_anim_t0) < ANIM_FRAME_MS) {
        return;
    }
    s_anim_t0 = now;

    s_anim_step++;
    bool last = (s_anim_step >= ANIM_FRAMES);
    int t = (int)s_anim_step * 1000 / (ANIM_FRAMES - 1);
    if (t > 1000) {
        t = 1000;
    }
    int p = anim_ease(t);

    /* 세로 슬라이드: 열 때 아래→위, 닫을 때 위→아래 */
    int dy = UI_H - (UI_H * p) / 1000;
    if (s_anim_kind == ANIM_BACK) {
        dy = -dy;
    }

    /* 스프라이트 안에서 배경 + 이동한 프레임을 완성한 뒤 한 번만 전송 */
    int y0 = (dy > 0) ? dy : 0;
    int h = UI_H - y0;
    if (h < 1) {
        h = 1;
    }
    s_shift_y = dy;
    display_set_clip(0, (int16_t)y0, UI_W, (uint16_t)h);
    display_fill_rect(0, (int16_t)y0, UI_W, (uint16_t)h, UI_BG);
    shell_draw_body(false, 0);
    display_clear_clip();
    s_shift_y = 0;
    display_flush();

    if (last) {
        /* 마지막 프레임은 이미 dx=0 의 최종 화면이다: 다시 그리지 않는다 */
        s_anim_kind = ANIM_NONE;
    }
}

/* ------------------------------------------------------------------ 값 */

static bool entry_visible(const sh_entry_t *e)
{
    switch (e->req) {
    case REQ_FM:  return s_ui.mode == RADIO_MODE_FM;
    case REQ_AM:  return s_ui.mode == RADIO_MODE_AM;
    case REQ_SSB: return band_is_ssb(s_ui.mode);
    case REQ_AMSSB: return s_ui.mode == RADIO_MODE_AM || band_is_ssb(s_ui.mode);
    default:      return true;
    }
}

/* Wi-Fi / Bluetooth 목록에는 Back 줄도 Go to Radio 줄도 두지 않는다
   (홀드 Back 으로는 그대로 나간다). 예외는 이 한 곳에서만 관리한다. */
static bool cat_has_back(int cat)
{
    return !(cat == 4 || cat == 5);        /* Network(Wi-Fi), Bluetooth */
}

/* "Go to Radio" 는 Radio / Tune / Audio 세 카테고리에만 둔다 */
static bool cat_has_radio(int cat)
{
    return cat >= 0 && cat < 3 && cat_has_back(cat);
}

static int cat_visible_count(int cat)
{
    const sh_cat_t *c = &s_cats[cat];
    int n = (cat_has_back(cat) ? 1 : 0) + (cat_has_radio(cat) ? 1 : 0);
    for (int i = 0; i < c->count; ++i) {
        if (entry_visible(&c->items[i])) {
            ++n;
        }
    }
    return n;
}

static const sh_entry_t s_back_row = {"Back", NULL, SH_BACK, 0, HMI_MENU,
                                      REQ_ANY};
static const sh_entry_t s_radio_row = {"Go to Radio", NULL, SH_RADIO, 0,
                                       HMI_MENU, REQ_ANY};

static const sh_entry_t *cat_item(int cat, int idx)
{
    const sh_cat_t *c = &s_cats[cat];
    int n = cat_visible_count(cat);
    int off = 0;
    if (cat_has_back(cat)) {
        if (idx <= 0) {
            return &s_back_row;
        }
        off = 1;
    }
    if (cat_has_radio(cat) && idx >= n - 1) {
        return &s_radio_row;
    }
    int want = idx - off;          /* 목록 항목 기준 0부터 */
    int k = 0;
    for (int i = 0; i < c->count; ++i) {
        if (!entry_visible(&c->items[i])) {
            continue;
        }
        if (k++ == want) {
            return &c->items[i];
        }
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
        case TG_UNKNOWN: return addons_unknown_sources();
        case TG_ROOT:    return addons_root();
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
    return e->kind == SH_TGL;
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

/* 24x24 도트 아이콘: 비트맵 마스크를 그대로 찍는다 */
static void sh_icon1(int id, int cx, int cy, uint16_t col)
{
    if (id < 0 || id > 16) {
        id = 0;
    }
    for (int row = 0; row < 24; ++row) {
        const char *line = UI_ICON[id][row];
        for (int c = 0; c < 24; ++c) {
            if (line[c] != '#') {
                continue;
            }
            display_fill_rect((int16_t)(cx - 12 + c), (int16_t)(cy - 12 + row),
                              1, 1, col);
        }
    }
}

/* 2px 굵기: 같은 아이콘을 1px 겹쳐 세 번 그린다 */
static void sh_icon(int id, int cx, int cy, uint16_t col)
{
    sh_icon1(id, cx, cy, col);
}

/* 비선택 타일에도 아이콘별 포인트 컬러 */
static uint16_t icon_color(int id)
{
    switch (id) {
    case 0:  return UI_BLUE;    /* Radio */
    case 1:  return UI_GOLD;    /* Tune */
    case 2:  return UI_OK;      /* Audio */
    case 3:  return UI_WARN;    /* Display */
    case 4:  return UI_BLUE;    /* Network */
    case 5:  return UI_ACC;     /* Bluetooth */
    case 6:  return UI_GOLD;    /* Presets */
    case 7:  return UI_MUTED;   /* Tools */
    case 8:  return UI_FG;      /* System */
    case 9:  return UI_OK;      /* Decode */
    case 10: return UI_MUTED;   /* Clock */
    case 11: return UI_GOLD;    /* Weather */
    case 14: return UI_ACC;     /* Files */
    case 15: return UI_RED;     /* Add-ons */
    default: return UI_MUTED;
    }
}

/* ------------------------------------------------------------ 헤더/공통 */

static void shell_header(const char *title, int page, int pages)
{
    char buf[24];
    int sy = s_shift_y;
    display_fill_rect(0, (int16_t)(0 + sy), UI_W, 20, UI_BG);
    if (title && title[0]) {
        display_draw_text(10, (int16_t)(2 + sy), title, DISPLAY_FONT_SMALL,
                          UI_FG, UI_BG, DISPLAY_DATUM_TL);
    } else if (s_ui.clock[0]) {
        display_draw_text(10, (int16_t)(4 + sy), s_ui.clock,
                          DISPLAY_FONT_TINY, UI_MUTED, UI_BG,
                          DISPLAY_DATUM_TL);
    }
    if (pages > 1) {
        snprintf(buf, sizeof(buf), "%d/%d", page + 1, pages);
        display_draw_text(UI_W - 10, (int16_t)(5 + sy), buf,
                          DISPLAY_FONT_TINY, UI_MUTED, UI_BG,
                          DISPLAY_DATUM_TR);
    }
}

static void page_dots(int count, int cur, int y)
{
    y += s_shift_y;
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

/* 디코더 타일 그리드: 타일 하나를 그린다 (부분 갱신에도 쓴다) */
static void dx_tile_draw(int idx, int dx)
{
    if (idx < 0 || idx >= DX_TILE_COUNT) {
        return;
    }
    const int tw = 57;
    const int th = 58;
    const int gapx = 4;
    const int gapy = 6;
    const int gx = (UI_W - (GRID_COLS * tw + (GRID_COLS - 1) * gapx)) / 2;
    const int gy = 26;
    int pos = idx % GRID_PER;
    int col = pos % GRID_COLS;
    int row = pos / GRID_COLS;
    int x = gx + col * (tw + gapx) + dx;
    int y = gy + row * (th + gapy) + s_shift_y;
    bool cur = (idx == s_dgrid_cur);
    uint16_t fill = cur ? UI_HSEL : UI_PANEL;
    display_fill_round_rect((int16_t)x, (int16_t)y, (uint16_t)tw,
                            (uint16_t)th, 14, fill);
    display_draw_round_rect((int16_t)x, (int16_t)y, (uint16_t)tw,
                            (uint16_t)th, 14, cur ? UI_ACC : UI_LINE);
    const char *const *art = UI_DX_ICON[idx];
    uint16_t ic = cur ? UI_ACC_HI : s_dx_tiles[idx].accent;
    for (int r = 0; r < 24; ++r) {
        for (int c = 0; c < 24; ++c) {
            if (art[r][c] == '#') {
                display_fill_rect((int16_t)(x + tw / 2 - 12 + c),
                                  (int16_t)(y + 10 + r), 1, 1, ic);
            }
        }
    }
    char lbl[16];
    fit_text(lbl, sizeof(lbl), tr(s_dx_tiles[idx].label), DISPLAY_FONT_TINY,
             tw - 6);
    display_draw_text((int16_t)(x + tw / 2), (int16_t)(y + th - 15), lbl,
                      DISPLAY_FONT_TINY, UI_FG, fill, DISPLAY_DATUM_TC);
}

static void dx_grid_draw(bool clear_bg)
{
    if (clear_bg) {
        display_fill_screen(UI_BG);
    }
    shell_header(tr("Decode"), 0, 1);
    for (int i = 0; i < DX_TILE_COUNT; ++i) {
        dx_tile_draw(i, 0);
    }
}

/* 메뉴 타일 하나 (부분 갱신에도 쓴다) */
static void grid_tile_draw(int idx, int dx)
{
    if (idx < 0 || idx >= CAT_COUNT) {
        return;
    }
    const int tw = 57;
    const int th = 58;
    const int gapx = 4;
    const int gapy = 6;
    const int gx = (UI_W - (GRID_COLS * tw + (GRID_COLS - 1) * gapx)) / 2;
    const int gy = 26;
    /* 2페이지(idx >= GRID_PER)도 화면 안 좌표로 그려야 보인다 */
    int pos = idx % GRID_PER;
    int col = pos % GRID_COLS;
    int row = pos / GRID_COLS;
    int x = gx + col * (tw + gapx) + dx;
    int y = gy + row * (th + gapy) + s_shift_y;
    bool cur = (idx == s_grid_cur);
    uint16_t fill = cur ? UI_HSEL : UI_PANEL;
    display_fill_round_rect((int16_t)x, (int16_t)y, (uint16_t)tw,
                            (uint16_t)th, 14, fill);
    display_draw_round_rect((int16_t)x, (int16_t)y, (uint16_t)tw,
                            (uint16_t)th, 14, cur ? UI_ACC : UI_LINE);
    sh_icon(s_cats[idx].icon, x + tw / 2, y + 22,
            cur ? UI_ACC_HI : icon_color(s_cats[idx].icon));
    char lbl[16];
    fit_text(lbl, sizeof(lbl),
             tr(s_cats[idx].tile ? s_cats[idx].tile : s_cats[idx].label),
             DISPLAY_FONT_TINY, tw - 6);
    display_draw_text((int16_t)(x + tw / 2), (int16_t)(y + th - 15), lbl,
                      DISPLAY_FONT_TINY, UI_FG, fill, DISPLAY_DATUM_TC);
}

static void grid_draw(bool clear_bg, int dx)
{
    if (clear_bg) {
        display_fill_screen(UI_BG);
    }
    int pages = (CAT_COUNT + GRID_PER - 1) / GRID_PER;
    int page = s_grid_cur / GRID_PER;
    shell_header(tr("Settings"), page, pages);

    for (int i = 0; i < GRID_PER; ++i) {
        int idx = page * GRID_PER + i;
        if (idx >= CAT_COUNT) {
            break;
        }
        grid_tile_draw(idx, dx);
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
    shell_header(tr(s_cats[s_cat].label), page, pages);

    const int rh = 30;
    const int gap = 3;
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
        int y = 24 + i * (rh + gap) + s_shift_y;
        bool cur = (idx == s_cur);
        uint16_t fill = cur ? UI_HSEL : UI_PANEL;
        display_fill_round_rect((int16_t)(x0 + dx), (int16_t)y, (uint16_t)w,
                                (uint16_t)rh, 12, fill);
        if (cur) {
            display_draw_round_rect((int16_t)(x0 + dx), (int16_t)y,
                                    (uint16_t)w, (uint16_t)rh, 12, UI_ACC);
        }

        int ix = x0 + dx + 21;
        sh_icon(s_cats[s_cat].icon, ix, y + 15,
                cur ? UI_ACC_HI : icon_color(s_cats[s_cat].icon));

        char lbl[24];
        fit_text(lbl, sizeof(lbl), tr(e->label), DISPLAY_FONT_SMALL,
                 w - 120);
        display_draw_text((int16_t)(x0 + dx + 40), (int16_t)(y + 3), lbl,
                          DISPLAY_FONT_SMALL, cur ? UI_ACC_HI : UI_FG, fill,
                          DISPLAY_DATUM_TL);
        if (e->sub) {
            char sub[40];
            fit_text(sub, sizeof(sub), tr(e->sub), DISPLAY_FONT_TINY,
                     w - 120);
            display_draw_text((int16_t)(x0 + dx + 40), (int16_t)(y + 19), sub,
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
    } else if (s_level == 2) {
        dx_grid_draw(clear_bg);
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
    bool was_anim = anim_busy();
    anim_cancel();
    if (s_level == 2) {
        int prev = s_dgrid_cur;
        s_dgrid_cur = (s_dgrid_cur + d + DX_TILE_COUNT) % DX_TILE_COUNT;
        if (s_anim_on && !was_anim) {
            dx_tile_draw(prev, 0);
            dx_tile_draw(s_dgrid_cur, 0);
            display_flush();
        } else {
            dx_grid_draw(true);
            display_flush();
        }
    } else if (s_level == 0) {
        int n = grid_count();
        int prev = s_grid_cur;
        s_grid_cur = (s_grid_cur + d + n) % n;
        if (s_anim_on && !was_anim) {
            if (prev / GRID_PER != s_grid_cur / GRID_PER) {
                /* 페이지가 넘어가면 두 타일만으로는 부족하다: 전체를 다시 그린다 */
                shell_draw_body(true, 0);
                display_flush();
            } else {
                /* 같은 페이지: 바뀐 두 타일만 다시 그린다 */
                grid_tile_draw(prev, 0);
                grid_tile_draw(s_grid_cur, 0);
                display_flush();
            }
        } else {
            shell_draw_body(true, 0);
        }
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
    /* 하위 화면으로 넘어가기 전에 진행 중인 슬라이드를 끝낸다 */
    anim_cancel();
    switch (page) {
    case PG_WIFI:    open_wifi_app(); break;
    case PG_TIME:    open_time_set(); break;
    case PG_FAV:     open_favorites(); break;
    case PG_ATS:     open_ats_list(); break;
    case PG_EIBI:    open_eibi_app(); break;
    case PG_SPLASH:  open_splash_app(); break;
    case PG_ABOUT:   open_about(); break;
    /* [미완성] 디코더 진입 차단: 화면/소스는 그대로 두고 메뉴에서만 숨김
    case PG_DECODE:  app_open_decode(); break;
    case PG_DECODE_CFG: decode_cfg_open(); break;
    */
    case PG_CLOCK:   app_open_clock(); break;
    case PG_WEATHER: app_open_weather(); break;
    case PG_BLERST:  open_ble_rst_confirm(); break;
    case PG_FILES:   files_open(0); break;
    case PG_FILES_NEW: files_open_keypad(0); break;
    case PG_FILES_REN: files_open(1); break;
    case PG_FILES_DEL: files_open(2); break;
    case PG_ADDON_SET: addons_settings_open(); break;
    case PG_LANG:    lang_open(); break;
    default: break;
    }
}

static void entry_activate(const sh_entry_t *e)
{
    switch (e->kind) {
    case SH_BACK:
        shell_press(true);
        break;
    case SH_RADIO:
        page_radio();
        break;
    case SH_OPT:
        anim_cancel();
        options_open(e->page, e->arg);
        break;
    case SH_VOL:
        anim_cancel();
        open_volume(true);
        break;
    case SH_BRT:
        anim_cancel();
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
        case TG_UNKNOWN:
            addons_set_unknown_sources(!addons_unknown_sources());
            break;
        case TG_ROOT:
            addons_set_root(!addons_root());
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
    if (s_level == 2) {
        /* [미완성] 디코더 타일 선택 (현재는 진입 경로 없음) */
        int idx = s_dgrid_cur;
        anim_cancel();
        if (idx == DX_TILE_CFG) {
            decode_cfg_open();
        } else {
            app_open_decode_mode(s_dx_tiles[idx].mode);
        }
        return;
    }
    if (s_level == 0) {
        s_cat = s_grid_cur;
        /* [미완성] 디코더 타일 페이지 — 카테고리가 숨겨져 있어 지금은
           진입할 수 없다. 다시 열 때 살린다.
        if (s_cat == CAT_DECODE) {
            s_level = 2;
            s_dgrid_cur = 0;
            s_nav_ms = now_ms();
            if (s_anim_on) {
                anim_begin(ANIM_FORWARD);
            } else {
                shell_draw_body(true, 0);
            }
            return;
        }
        */
        (void)CAT_DECODE;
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

/* --------------------------------------------------- 레벨 슬라이더 */

/* 상단 가로 알약형 슬라이더 (볼륨 / 밝기 공용).
   화면 맨 위 한 줄만 덮어 주파수 히어로 카드는 그대로 보인다. */
static void top_pill_slider(int icon, const char *label, const char *value,
                            int level, int max_level, bool dim)
{
    /* 상단 칩 줄(CHIP_Y..)을 그대로 덮는 가로 알약.
       헤더와 주파수 히어로 카드는 가리지 않는다. */
    const int x = 6;
    const int y = CHIP_Y;
    const int w = UI_W - 12;
    const int h = CHIP_H;
    const uint16_t fill = UI_PANEL;

    display_fill_rect(0, 17, UI_W, CHIP_H + 2, UI_BG);
    display_fill_round_rect((int16_t)x, (int16_t)y, (uint16_t)w, (uint16_t)h,
                            13, fill);
    display_draw_round_rect((int16_t)x, (int16_t)y, (uint16_t)w, (uint16_t)h,
                            13, UI_LINE);

    sh_icon(icon, x + 22, y + h / 2, UI_ACC_HI);
    display_draw_text((int16_t)(x + 40), (int16_t)(y + 9), label,
                      DISPLAY_FONT_TINY, UI_MUTED, fill, DISPLAY_DATUM_TL);

    const int tx = x + 70;
    const int tw = w - 70 - 58;
    const int th = 6;
    const int ty = y + (h - th) / 2;
    display_fill_round_rect((int16_t)tx, (int16_t)ty, (uint16_t)tw,
                            (uint16_t)th, 3, UI_TRACK);
    int lv = level < 0 ? 0 : (level > max_level ? max_level : level);
    int fw = (tw - 4) * lv / (max_level > 0 ? max_level : 1);
    if (fw > 0) {
        display_fill_round_rect((int16_t)(tx + 2), (int16_t)(ty + 2),
                                (uint16_t)fw, (uint16_t)(th - 4), 1,
                                UI_ACC);
    }
    int kx = tx + 2 + fw - 7;
    if (kx < tx - 4) { kx = tx - 4; }
    if (kx > tx + tw - 10) { kx = tx + tw - 10; }
    display_fill_round_rect((int16_t)kx, (int16_t)(y + 6), 16, 16, 8,
                            UI_FG);

    display_draw_text((int16_t)(x + w - 14), (int16_t)(y + 5), value,
                      DISPLAY_FONT_SMALL, dim ? UI_MUTED : UI_FG, fill,
                      DISPLAY_DATUM_TR);
}

void slider_volume_draw(const ui_state_t *s)
{
    ui_draw_all(s);

    int vol = s->volume;
    if (vol < 0) { vol = 0; }
    if (vol > 63) { vol = 63; }
    char buf[8];
    snprintf(buf, sizeof(buf), "%d", vol);
    top_pill_slider(2, "VOL", buf, vol, 63, false);
}

void slider_bright_draw(void)
{
    ui_draw_all(&s_ui);

    int lv = s_brightness;
    if (lv < 1) { lv = 1; }
    if (lv > 100) { lv = 100; }
    char buf[8];
    if (s_auto_bright) {
        snprintf(buf, sizeof(buf), "AUTO");
        top_pill_slider(3, "BRT", buf, lv, 100, true);
    } else {
        snprintf(buf, sizeof(buf), "%d%%", lv);
        top_pill_slider(3, "BRT", buf, lv, 100, false);
    }
}

/* 하위 화면에서 한 단계 돌아오기 (LONG) */
void shell_return(void)
{
    if (s_cat < 0 || s_cat >= CAT_COUNT) {
        shell_open();
        return;
    }
    /* Decode opens as a 5x2 tile page, not a list: coming back must land on
       the tiles again instead of the old category list. */
    if (s_level < 1) {
        s_level = 1;
    }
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
