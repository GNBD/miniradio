/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * The `mr` module for Lua add-ons (docs/lua-api.md).
 *
 * Permissions belong to the running script, not to the call site: a state
 * created for an app or a background service carries one mr_ctx_t with the
 * Root bit snapshot, and every API checks it before touching hardware or
 * files outside /flash/addons.
 *
 * No API exposes eFuse, Secure Boot or flash encryption - they are not
 * reachable from Lua at all.
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <strings.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "driver/gpio.h"

#include "lauxlib.h"
#include "lualib.h"

#include "si4732.h"
#include "si4732_patch.h"
#include "band.h"
#include "display.h"
#include "ui.h"
#include "app.h"
#include "audio.h"
#include "hmi.h"
#include "storage.h"
#include "flashfs.h"
#include "lang.h"
#include "addons.h"
#include "wifi.h"
#include "audio_stream.h"
#include "lua_mr.h"

#define LUA_MEM_CAPS (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#define LUA_MAX_INSTRUCTIONS 8000000

typedef struct {
    bool app;
    bool root;
    char file[40];
    int  budget;
} mr_ctx_t;

static char s_err[160];
static lua_State *s_L;
static mr_ctx_t *s_ctx;

static void *psram_alloc(void *ud, void *ptr, size_t osize, size_t nsize)
{
    (void)ud;
    (void)osize;
    if (nsize == 0) {
        heap_caps_free(ptr);
        return NULL;
    }
    void *p = heap_caps_realloc(ptr, nsize, LUA_MEM_CAPS);
    if (!p) {
        p = heap_caps_realloc(ptr, nsize, MALLOC_CAP_8BIT);
    }
    return p;
}

static mr_ctx_t *ctx(lua_State *L)
{
    return *(mr_ctx_t **)lua_getextraspace(L);
}

static void hook_count(lua_State *L, lua_Debug *ar)
{
    (void)ar;
    mr_ctx_t *c = ctx(L);
    if (addons_exit_requested()) {
        luaL_error(L, "E_EXIT");
    }
    if (c && --c->budget <= 0) {
        luaL_error(L, "E_BUDGET: instruction budget exceeded");
    }
}

static void reset_budget(lua_State *L)
{
    mr_ctx_t *c = ctx(L);
    if (c) {
        c->budget = LUA_MAX_INSTRUCTIONS;
    }
}

const char *mr_lua_error(void)
{
    return s_err;
}

/* ------------------------------------------------------------ 권한 */

static int deny_root(lua_State *L, const char *api)
{
    addons_toast(tr("Root required"));
    snprintf(s_err, sizeof(s_err), "root required: %s", api);
    lua_pushnil(L);
    lua_pushstring(L, s_err);
    return 2;
}

static int deny_app(lua_State *L)
{
    lua_pushnil(L);
    lua_pushstring(L, "app only");
    return 2;
}

/* 애드온은 /flash 읽기 전용: 자기 스택이 PSRAM 이라 flash 쓰기가 금지된다. */
static int deny_ro(lua_State *L)
{
    lua_pushnil(L);
    lua_pushstring(L, "read-only add-on");
    return 2;
}

/* ------------------------------------------------------------- 라디오 */

static int l_get_freq(lua_State *L)
{
    lua_pushinteger(L, (lua_Integer)s_ui.freq_hz);
    return 1;
}

static int l_set_freq(lua_State *L)
{
    lua_Integer hz = luaL_checkinteger(L, 1);
    /* The ceiling only rejects values no band can reach: the current band
       still decides where the dial lands, so FM broadcast (64-108 MHz) and
       the VHF air band go through band_clamp_freq like every other screen. */
    if (hz < 0 || hz > 200000000) {
        return luaL_error(L, "E_ARG: bad frequency");
    }
    s_ui.freq_hz = band_clamp_freq(s_ui.band_idx, (uint32_t)hz);
    radio_tune();
    s_freq_dirty = true;
    mark_change();
    s_ui.preset_slot = preset_index_for_freq(s_ui.freq_hz, s_ui.band_idx);
    lua_pushinteger(L, (lua_Integer)s_ui.freq_hz);
    return 1;
}

static int l_get_band(lua_State *L)
{
    lua_pushinteger(L, s_ui.band_idx);
    lua_pushstring(L, band_table[s_ui.band_idx].name);
    return 2;
}

static int l_get_band_name(lua_State *L)
{
    lua_pushstring(L, band_table[s_ui.band_idx].name);
    return 1;
}

static int l_set_band(lua_State *L)
{
    int idx = (int)luaL_checkinteger(L, 1);
    if (idx < 0 || (size_t)idx >= band_count) {
        return luaL_error(L, "E_ARG: band index");
    }
    set_band(idx);
    lua_pushinteger(L, s_ui.band_idx);
    lua_pushstring(L, band_table[s_ui.band_idx].name);
    return 2;
}

static const char *mode_name(radio_mode_t m)
{
    switch (m) {
    case RADIO_MODE_FM:  return "FM";
    case RADIO_MODE_AM:  return "AM";
    case RADIO_MODE_LSB: return "LSB";
    default:             return "USB";
    }
}

static int l_get_mode(lua_State *L)
{
    lua_pushinteger(L, (lua_Integer)((int)s_ui.mode - (int)RADIO_MODE_AM));
    lua_pushstring(L, mode_name(s_ui.mode));
    return 2;
}

static int l_set_mode(lua_State *L)
{
    int idx;
    if (lua_isstring(L, 1)) {
        const char *m = lua_tostring(L, 1);
        if (strcasecmp(m, "FM") == 0) {
            idx = 0;
        } else if (strcasecmp(m, "AM") == 0) {
            idx = 1;
        } else if (strcasecmp(m, "LSB") == 0) {
            idx = 2;
        } else if (strcasecmp(m, "USB") == 0) {
            idx = 3;
        } else {
            return luaL_error(L, "E_ARG: mode name");
        }
    } else {
        idx = (int)luaL_checkinteger(L, 1);
    }
    if (idx < 0 || idx > 3) {
        return luaL_error(L, "E_ARG: mode index");
    }
    radio_mode_t m = (idx == 0) ? RADIO_MODE_FM
                                : (radio_mode_t)((int)RADIO_MODE_AM + (idx - 1));
    if (band_table[s_ui.band_idx].default_mode == RADIO_MODE_FM) {
        m = RADIO_MODE_FM;
    }
    s_ui.mode = m;
    sync_step();
    apply_step_snap();
    radio_ensure_mode();
    radio_tune();
    mark_change();
    lua_pushinteger(L, (lua_Integer)((int)s_ui.mode - (int)RADIO_MODE_AM));
    lua_pushstring(L, mode_name(s_ui.mode));
    return 2;
}

static int l_get_vol(lua_State *L)
{
    lua_pushinteger(L, audio_get_volume());
    return 1;
}

static int l_set_vol(lua_State *L)
{
    int v = (int)luaL_checkinteger(L, 1);
    if (v < 0) { v = 0; }
    if (v > 63) { v = 63; }
    s_ui.volume = (uint8_t)v;
    radio_set_volume();
    mark_change();
    lua_pushinteger(L, v);
    return 1;
}

static int l_get_rssi(lua_State *L)
{
    lua_pushinteger(L, s_ui.have_rsq ? s_ui.rsq.rssi : 0);
    return 1;
}

static int l_get_snr(lua_State *L)
{
    lua_pushinteger(L, s_ui.have_rsq ? s_ui.rsq.snr : 0);
    return 1;
}

static int l_seek(lua_State *L)
{
    bool up = lua_toboolean(L, 1) != 0;
    if (!seek_start(up)) {
        lua_pushnil(L);
        lua_pushstring(L, "seek busy");
        return 2;
    }
    lua_pushinteger(L, (lua_Integer)s_ui.freq_hz);
    return 1;
}

static int l_get_step(lua_State *L)
{
    lua_pushinteger(L, (lua_Integer)eff_step_hz());
    return 1;
}

static int l_set_step(lua_State *L)
{
    int v = (int)luaL_checkinteger(L, 1);
    int slot = mode_slot(s_ui.mode);
    int n = step_count(slot);
    int idx = -1;
    for (int i = 0; i < n; ++i) {
        if ((int)step_at(slot, i) == v) {
            idx = i;
        }
    }
    if (idx < 0 && v >= 0 && v < n) {
        idx = v;
    }
    if (idx < 0) {
        return luaL_error(L, "E_ARG: step");
    }
    set_step_idx_cur(idx);
    sync_step();
    apply_step_snap();
    radio_tune();
    mark_change();
    lua_pushinteger(L, (lua_Integer)eff_step_hz());
    return 1;
}

static int l_get_bw(lua_State *L)
{
    lua_pushinteger(L, (lua_Integer)s_bw[mode_slot(s_ui.mode)]);
    return 1;
}

static int l_set_bw(lua_State *L)
{
    int idx = (int)luaL_checkinteger(L, 1);
    if (idx < 0 || idx > bw_max()) {
        return luaL_error(L, "E_ARG: bandwidth");
    }
    s_bw[mode_slot(s_ui.mode)] = (uint8_t)idx;
    bw_apply();
    sync_step();
    mark_change();
    lua_pushinteger(L, idx);
    return 1;
}

static int l_get_bfo(lua_State *L)
{
    lua_pushinteger(L, (lua_Integer)s_bfo);
    return 1;
}

static int l_set_bfo(lua_State *L)
{
    int hz = (int)luaL_checkinteger(L, 1);
    if (hz < -BFO_MAX_HZ) { hz = -BFO_MAX_HZ; }
    if (hz > BFO_MAX_HZ) { hz = BFO_MAX_HZ; }
    s_bfo = hz;
    if (band_is_ssb(s_ui.mode)) {
        si4732_set_bfo(&s_radio, radio_bfo_value());
    }
    sync_step();
    mark_change();
    lua_pushinteger(L, hz);
    return 1;
}

static int l_scan_ats(lua_State *L)
{
    if (!s_radio_ok || s_ui.mode != RADIO_MODE_FM) {
        lua_pushnil(L);
        lua_pushstring(L, "FM only");
        return 2;
    }
    ats_start();
    uint32_t t0 = (uint32_t)(esp_timer_get_time() / 1000);
    while (s_ats != ATS_IDLE && s_ats != ATS_DONE) {
        vTaskDelay(pdMS_TO_TICKS(50));
        if ((uint32_t)(esp_timer_get_time() / 1000) - t0 >
            (uint32_t)SEEK_TIMEOUT + 20000u) {
            ats_cancel();
            lua_pushnil(L);
            lua_pushstring(L, "timeout");
            return 2;
        }
        if (addons_exit_requested()) {
            ats_cancel();
            return luaL_error(L, "E_EXIT");
        }
    }
    lua_pushinteger(L, s_ats_list.count);
    return 1;
}

static int l_get_mute(lua_State *L)
{
    lua_pushboolean(L, !s_squelch_muted);
    return 1;
}

static int l_set_mute(lua_State *L)
{
    bool on = lua_toboolean(L, 1) != 0;
    si4732_set_mute(&s_radio, on);
    lua_pushboolean(L, on);
    return 1;
}

static int l_get_agc(lua_State *L)
{
    lua_pushinteger(L, s_agc_idx);
    return 1;
}

static int l_set_agc(lua_State *L)
{
    int v = (int)luaL_checkinteger(L, 1);
    if (v < -1 || v > agc_max_idx()) {
        return luaL_error(L, "E_ARG: agc");
    }
    s_agc_idx = (int8_t)v;
    agc_apply();
    mark_change();
    lua_pushinteger(L, v);
    return 1;
}

static int l_get_avc(lua_State *L)
{
    lua_pushinteger(L, s_avc);
    return 1;
}

static int l_set_avc(lua_State *L)
{
    int v = (int)luaL_checkinteger(L, 1);
    if (v < 12) { v = 12; }
    if (v > 90) { v = 90; }
    s_avc = (uint8_t)v;
    dsp_apply();
    mark_change();
    lua_pushinteger(L, v);
    return 1;
}

static int l_get_softmute(lua_State *L)
{
    lua_pushinteger(L, s_softmute);
    return 1;
}

static int l_set_softmute(lua_State *L)
{
    int v = (int)luaL_checkinteger(L, 1);
    if (v < 0) { v = 0; }
    if (v > 63) { v = 63; }
    s_softmute = (uint8_t)v;
    dsp_apply();
    mark_change();
    lua_pushinteger(L, v);
    return 1;
}

static int l_get_deemph(lua_State *L)
{
    lua_pushinteger(L, s_deemph_75 ? 75 : 50);
    return 1;
}

static int l_set_deemph(lua_State *L)
{
    bool on;
    if (lua_isboolean(L, 1)) {
        on = lua_toboolean(L, 1) != 0;
    } else {
        int v = (int)luaL_checkinteger(L, 1);
        on = (v != 50);
    }
    s_deemph_75 = on;
    si4732_set_deemphasis(&s_radio, on);
    mark_change();
    lua_pushinteger(L, on ? 75 : 50);
    return 1;
}

static int l_get_stereo(lua_State *L)
{
    lua_pushboolean(L, !s_stereo_force);
    return 1;
}

static int l_set_stereo(lua_State *L)
{
    bool on = lua_toboolean(L, 1) != 0;
    s_stereo_force = !on;
    si4732_set_stereo(&s_radio, s_stereo_force);
    mark_change();
    lua_pushboolean(L, on);
    return 1;
}

static int l_get_rds(lua_State *L)
{
    if (s_ui.mode != RADIO_MODE_FM || !s_rds.ps_valid) {
        lua_pushnil(L);
        lua_pushnil(L);
        return 2;
    }
    lua_pushstring(L, s_rds.ps);
    lua_pushstring(L, s_rds.rt_valid ? s_rds.rt : "");
    return 2;
}

static int l_get_batt(lua_State *L)
{
    if (!s_ui.have_battery && !s_batt.millivolt) {
        lua_pushnil(L);
        return 1;
    }
    lua_pushinteger(L, s_batt.millivolt);
    lua_pushinteger(L, s_batt.percent);
    return 2;
}

/* --------------------------------------------------------------- 프리셋 */

static int l_preset_count(lua_State *L)
{
    int used = 0;
    for (int i = 0; i < STORAGE_PRESET_SLOTS; ++i) {
        if (s_presets.slot[i].freq_hz) {
            ++used;
        }
    }
    lua_pushinteger(L, STORAGE_PRESET_SLOTS);
    lua_pushinteger(L, used);
    return 2;
}

static int l_preset_get(lua_State *L)
{
    int i = (int)luaL_checkinteger(L, 1) - 1;
    if (i < 0 || i >= STORAGE_PRESET_SLOTS || !s_presets.slot[i].freq_hz) {
        lua_pushnil(L);
        return 1;
    }
    lua_newtable(L);
    lua_pushinteger(L, s_presets.slot[i].freq_hz);
    lua_setfield(L, -2, "hz");
    lua_pushinteger(L, s_presets.slot[i].band);
    lua_setfield(L, -2, "band");
    lua_pushinteger(L, s_presets.slot[i].mode);
    lua_setfield(L, -2, "mode");
    lua_pushstring(L, preset_name_at(i));
    lua_setfield(L, -2, "name");
    return 1;
}

static int l_preset_save(lua_State *L)
{
    int i = (int)luaL_checkinteger(L, 1) - 1;
    if (i < 0 || i >= STORAGE_PRESET_SLOTS) {
        return luaL_error(L, "E_ARG: slot");
    }
    s_presets.slot[i].freq_hz = s_ui.freq_hz;
    s_presets.slot[i].band = (uint8_t)s_ui.band_idx;
    s_presets.slot[i].mode = (uint8_t)s_ui.mode;
    if (s_presets.count < i + 1) {
        s_presets.count = (uint8_t)(i + 1);
    }
    if (lua_isstring(L, 2)) {
        snprintf(s_pnames.name[i], STORAGE_NAME_LEN, "%s", lua_tostring(L, 2));
        storage_save_names(&s_pnames);
    }
    storage_save_presets(&s_presets);
    mark_change();
    lua_pushboolean(L, true);
    return 1;
}

static int l_preset_recall(lua_State *L)
{
    int i = (int)luaL_checkinteger(L, 1) - 1;
    if (i < 0 || i >= STORAGE_PRESET_SLOTS || !s_presets.slot[i].freq_hz) {
        lua_pushnil(L);
        return 1;
    }
    if (s_presets.slot[i].band != s_ui.band_idx) {
        s_ui.band_idx = s_presets.slot[i].band;
    }
    s_ui.freq_hz = s_presets.slot[i].freq_hz;
    s_ui.mode = (radio_mode_t)s_presets.slot[i].mode;
    sync_step();
    apply_step_snap();
    radio_apply();
    mark_change();
    lua_pushinteger(L, (lua_Integer)s_ui.freq_hz);
    return 1;
}

/* ------------------------------------------------------------- SI4732 */

static int l_si_get_prop(lua_State *L)
{
    int prop = (int)luaL_checkinteger(L, 1);
    uint16_t v = 0;
    if (!s_radio_ok) {
        lua_pushnil(L);
        return 1;
    }
    if (si4732_get_property(&s_radio, (uint16_t)prop, &v) != ESP_OK) {
        lua_pushnil(L);
        return 1;
    }
    lua_pushinteger(L, v);
    return 1;
}

static int l_si_set_prop(lua_State *L)
{
    int prop = (int)luaL_checkinteger(L, 1);
    int val = (int)luaL_checkinteger(L, 2);
    if (!ctx(L)->root) {
        return deny_root(L, "si_set_prop");
    }
    if (prop < 0 || prop > 0xFFFF || val < 0 || val > 0xFFFF) {
        return luaL_error(L, "E_ARG: property");
    }
    if (!s_radio_ok) {
        lua_pushboolean(L, false);
        return 1;
    }
    lua_pushboolean(L, si4732_set_property(&s_radio, (uint16_t)prop,
                                           (uint16_t)val) == ESP_OK);
    return 1;
}

/* ------------------------------------------------------------- 표시 */

static int color_arg(lua_State *L, int idx, uint16_t fallback)
{
    if (lua_isnil(L, idx) || !lua_isnumber(L, idx)) {
        return fallback;
    }
    return (uint16_t)lua_tointeger(L, idx);
}

static int l_clear(lua_State *L)
{
    if (!ctx(L)->app) {
        return deny_app(L);
    }
    display_fill_screen((uint16_t)color_arg(L, 1, UI_BG));
    return 0;
}

static int l_rect(lua_State *L)
{
    if (!ctx(L)->app) {
        return deny_app(L);
    }
    int x = (int)luaL_checkinteger(L, 1);
    int y = (int)luaL_checkinteger(L, 2);
    int w = (int)luaL_checkinteger(L, 3);
    int h = (int)luaL_checkinteger(L, 4);
    uint16_t col = (uint16_t)color_arg(L, 5, UI_PANEL);
    int r = lua_isnumber(L, 6) ? (int)lua_tointeger(L, 6) : 0;
    if (r > 0) {
        display_fill_round_rect((int16_t)x, (int16_t)y, (uint16_t)w,
                                (uint16_t)h, (uint16_t)r, col);
    } else {
        display_fill_rect((int16_t)x, (int16_t)y, (uint16_t)w, (uint16_t)h, col);
    }
    return 0;
}

static int l_text(lua_State *L)
{
    if (!ctx(L)->app) {
        return deny_app(L);
    }
    int x = (int)luaL_checkinteger(L, 1);
    int y = (int)luaL_checkinteger(L, 2);
    const char *s = luaL_checkstring(L, 3);
    uint16_t col = (uint16_t)color_arg(L, 4, UI_FG);
    int sz = lua_isnumber(L, 5) ? (int)lua_tointeger(L, 5) : 15;
    display_font_t f = (sz <= 8) ? DISPLAY_FONT_TINY
                     : (sz >= 26) ? DISPLAY_FONT_LARGE
                     : DISPLAY_FONT_SMALL;
    display_draw_text((int16_t)x, (int16_t)y, s, f, col, UI_BG,
                      DISPLAY_DATUM_TL);
    return 0;
}

static int l_line(lua_State *L)
{
    if (!ctx(L)->app) {
        return deny_app(L);
    }
    int x1 = (int)luaL_checkinteger(L, 1);
    int y1 = (int)luaL_checkinteger(L, 2);
    int x2 = (int)luaL_checkinteger(L, 3);
    int y2 = (int)luaL_checkinteger(L, 4);
    display_draw_line((int16_t)x1, (int16_t)y1, (int16_t)x2, (int16_t)y2,
                      (uint16_t)color_arg(L, 5, UI_FG));
    return 0;
}

static int l_pixel(lua_State *L)
{
    if (!ctx(L)->app) {
        return deny_app(L);
    }
    int x = (int)luaL_checkinteger(L, 1);
    int y = (int)luaL_checkinteger(L, 2);
    display_fill_rect((int16_t)x, (int16_t)y, 1, 1,
                      (uint16_t)color_arg(L, 3, UI_FG));
    return 0;
}

static void circle_points(lua_State *L, int cx, int cy, int r, uint16_t col,
                          bool fill)
{
    if (fill) {
        for (int dy = -r; dy <= r; ++dy) {
            int dx = 0;
            while (dx * dx + dy * dy <= r * r) {
                ++dx;
            }
            --dx;
            display_fill_rect((int16_t)(cx - dx), (int16_t)(cy + dy),
                              (uint16_t)(2 * dx + 1), 1, col);
        }
        return;
    }
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        display_fill_rect((int16_t)(cx + x), (int16_t)(cy + y), 1, 1, col);
        display_fill_rect((int16_t)(cx + y), (int16_t)(cy + x), 1, 1, col);
        display_fill_rect((int16_t)(cx - y), (int16_t)(cy + x), 1, 1, col);
        display_fill_rect((int16_t)(cx - x), (int16_t)(cy + y), 1, 1, col);
        display_fill_rect((int16_t)(cx - x), (int16_t)(cy - y), 1, 1, col);
        display_fill_rect((int16_t)(cx - y), (int16_t)(cy - x), 1, 1, col);
        display_fill_rect((int16_t)(cx + y), (int16_t)(cy - x), 1, 1, col);
        display_fill_rect((int16_t)(cx + x), (int16_t)(cy - y), 1, 1, col);
        ++y;
        if (err < 0) {
            err += 2 * y + 1;
        } else {
            --x;
            err += 2 * (y - x) + 1;
        }
    }
    (void)L;
}

static int l_circle(lua_State *L)
{
    if (!ctx(L)->app) {
        return deny_app(L);
    }
    int cx = (int)luaL_checkinteger(L, 1);
    int cy = (int)luaL_checkinteger(L, 2);
    int r = (int)luaL_checkinteger(L, 3);
    circle_points(L, cx, cy, r, (uint16_t)color_arg(L, 4, UI_FG), false);
    return 0;
}

static int l_fill_circle(lua_State *L)
{
    if (!ctx(L)->app) {
        return deny_app(L);
    }
    int cx = (int)luaL_checkinteger(L, 1);
    int cy = (int)luaL_checkinteger(L, 2);
    int r = (int)luaL_checkinteger(L, 3);
    circle_points(L, cx, cy, r, (uint16_t)color_arg(L, 4, UI_ACC), true);
    return 0;
}

static int l_toast(lua_State *L)
{
    addons_toast(luaL_checkstring(L, 1));
    return 0;
}

static int l_flush(lua_State *L)
{
    if (!ctx(L)->app) {
        return deny_app(L);
    }
    display_flush();
    return 0;
}

static int l_rgb(lua_State *L)
{
    int r = (int)luaL_checkinteger(L, 1);
    int g = (int)luaL_checkinteger(L, 2);
    int b = (int)luaL_checkinteger(L, 3);
    lua_pushinteger(L, (lua_Integer)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) |
                                     ((b) >> 3)));
    return 1;
}

/* --------------------------------------------------------- 표시·시스템 */

static int l_get_brightness(lua_State *L)
{
    lua_pushinteger(L, s_brightness);
    return 1;
}

static int l_set_brightness(lua_State *L)
{
    if (!ctx(L)->root) {
        return deny_root(L, "set_brightness");
    }
    int v = (int)luaL_checkinteger(L, 1);
    if (v < 10) { v = 10; }
    if (v > 100) { v = 100; }
    s_auto_bright = false;
    s_brightness = (uint8_t)v;
    brightness_apply();
    mark_change();
    lua_pushinteger(L, v);
    return 1;
}

static int l_get_theme(lua_State *L)
{
    lua_pushinteger(L, s_theme);
    return 1;
}

static int l_set_theme(lua_State *L)
{
    int v = (int)luaL_checkinteger(L, 1);
    /* 0/3=Light, 1=Black, 2=White, 4=Dark, 5=Green, 7=Blue, 8=Amber,
       9=Coral. 6 은 커스텀 레이아웃 전용이라 애드온에서는 막는다. */
    if (v < 0 || v > 9 || v == UI_THEME_CUSTOM) {
        return luaL_error(L, "E_ARG: theme");
    }
    s_theme = (uint8_t)v;
    ui_theme_set(v);
    mark_change();
    lua_pushinteger(L, v);
    return 1;
}

static int l_save_settings(lua_State *L)
{
    if (!ctx(L)->root) {
        return deny_root(L, "save_settings");
    }
    /* flash 쓰기는 메인 루프가 한다(애드온 스택은 PSRAM). */
    mark_change();
    lua_pushboolean(L, true);
    return 1;
}

static int l_power_off(lua_State *L)
{
    if (!ctx(L)->root) {
        return deny_root(L, "power_off");
    }
    board_amp(false);
    si4732_set_mute(&s_radio, true);
    display_set_backlight(false);
    s_screen_off = true;
    lua_pushboolean(L, true);
    return 1;
}

/* ------------------------------------------------------------- GPIO */

static const int s_gpio_allow[] = {11, 12, 13, 14, 22, 23, 24, 25};

static bool gpio_allowed(int pin)
{
    for (size_t i = 0; i < sizeof(s_gpio_allow) / sizeof(s_gpio_allow[0]); ++i) {
        if (s_gpio_allow[i] == pin) {
            return true;
        }
    }
    return false;
}

static int l_gpio_mode(lua_State *L)
{
    int pin = (int)luaL_checkinteger(L, 1);
    const char *mode = luaL_checkstring(L, 2);
    if (!ctx(L)->root) {
        return deny_root(L, "gpio_mode");
    }
    if (!gpio_allowed(pin)) {
        lua_pushnil(L);
        lua_pushfstring(L, "%d is reserved on this board", pin);
        return 2;
    }
    gpio_config_t cfg = {
        .pin_bit_mask = 1ULL << pin,
        .mode = strcmp(mode, "out") == 0 ? GPIO_MODE_OUTPUT
                                         : GPIO_MODE_INPUT,
        .pull_up_en = strcmp(mode, "pullup") == 0 ? GPIO_PULLUP_ENABLE
                                                  : GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&cfg);
    lua_pushboolean(L, true);
    return 1;
}

static int l_gpio_read(lua_State *L)
{
    int pin = (int)luaL_checkinteger(L, 1);
    if (!ctx(L)->root) {
        return deny_root(L, "gpio_read");
    }
    if (!gpio_allowed(pin)) {
        lua_pushnil(L);
        lua_pushfstring(L, "%d is reserved on this board", pin);
        return 2;
    }
    lua_pushinteger(L, gpio_get_level((gpio_num_t)pin));
    return 1;
}

static int l_gpio_write(lua_State *L)
{
    int pin = (int)luaL_checkinteger(L, 1);
    int val = lua_toboolean(L, 2) ? 1 : 0;
    if (!ctx(L)->root) {
        return deny_root(L, "gpio_write");
    }
    if (!gpio_allowed(pin)) {
        lua_pushnil(L);
        lua_pushfstring(L, "%d is reserved on this board", pin);
        return 2;
    }
    gpio_set_level((gpio_num_t)pin, val);
    lua_pushboolean(L, true);
    return 1;
}

/* ------------------------------------------------------------- I2C */

static int l_i2c_write(lua_State *L)
{
    int addr = (int)luaL_checkinteger(L, 1);
    if (!ctx(L)->root) {
        return deny_root(L, "i2c_write");
    }
    if (addr == 0x11) {
        lua_pushnil(L);
        lua_pushstring(L, "0x11 is the SI4732");
        return 2;
    }
    if (addr < 0x08 || addr > 0x77) {
        return luaL_error(L, "E_ARG: address");
    }
    luaL_checktype(L, 2, LUA_TTABLE);
    uint8_t buf[32];
    int n = (int)luaL_len(L, 2);
    if (n < 1 || n > 32) {
        return luaL_error(L, "E_ARG: 1..32 bytes");
    }
    for (int i = 1; i <= n; ++i) {
        lua_rawgeti(L, 2, i);
        buf[i - 1] = (uint8_t)lua_tointeger(L, -1);
        lua_pop(L, 1);
    }
    i2c_device_config_t dc = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = (uint16_t)addr,
        .scl_speed_hz = 100000,
    };
    i2c_master_dev_handle_t dev = NULL;
    if (i2c_master_bus_add_device(s_i2c_bus, &dc, &dev) != ESP_OK) {
        lua_pushboolean(L, false);
        return 1;
    }
    esp_err_t err = i2c_master_transmit(dev, buf, (size_t)n, 50);
    i2c_master_bus_rm_device(dev);
    lua_pushboolean(L, err == ESP_OK);
    return 1;
}

static int l_i2c_read(lua_State *L)
{
    int addr = (int)luaL_checkinteger(L, 1);
    int len = (int)luaL_checkinteger(L, 2);
    if (!ctx(L)->root) {
        return deny_root(L, "i2c_read");
    }
    if (addr == 0x11) {
        lua_pushnil(L);
        lua_pushstring(L, "0x11 is the SI4732");
        return 2;
    }
    if (addr < 0x08 || addr > 0x77 || len < 1 || len > 32) {
        return luaL_error(L, "E_ARG: address/length");
    }
    i2c_device_config_t dc = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = (uint16_t)addr,
        .scl_speed_hz = 100000,
    };
    i2c_master_dev_handle_t dev = NULL;
    if (i2c_master_bus_add_device(s_i2c_bus, &dc, &dev) != ESP_OK) {
        lua_pushnil(L);
        return 1;
    }
    uint8_t buf[32];
    esp_err_t err = i2c_master_receive(dev, buf, (size_t)len, 50);
    i2c_master_bus_rm_device(dev);
    if (err != ESP_OK) {
        lua_pushnil(L);
        lua_pushstring(L, "i2c read failed");
        return 2;
    }
    lua_pushlstring(L, (const char *)buf, (size_t)len);
    return 1;
}

/* ------------------------------------------------------------- 파일 */

static bool path_ok(lua_State *L, const char *p, char *full, size_t n)
{
    if (!flashfs_path(p, full, n)) {
        lua_pushnil(L);
        lua_pushstring(L, "outside /flash");
        return false;
    }
    if (!ctx(L)->root) {
        if (strncmp(full, "/flash/addons/", 14) != 0 ||
            strstr(full, "/.") != NULL) {
            addons_toast(tr("Root required"));
            lua_pushnil(L);
            lua_pushstring(L, "root required: fs path");
            return false;
        }
    }
    return true;
}

static int l_fs_list(lua_State *L)
{
    const char *dir = lua_isstring(L, 1) ? lua_tostring(L, 1) : "addons";
    char full[176];
    if (!path_ok(L, dir, full, sizeof(full))) {
        return 2;
    }
    /* 목록 버퍼는 실행 중에만 PSRAM 에서 잡는다 (평소 0 바이트). */
    flashfs_entry_t *list = heap_caps_malloc(
        sizeof(flashfs_entry_t) * FLASHFS_MAX_ENTRIES, MALLOC_CAP_SPIRAM);
    if (!list) {
        lua_pushnil(L);
        lua_pushstring(L, "no memory");
        return 2;
    }
    int n = flashfs_list(dir, list, FLASHFS_MAX_ENTRIES);
    lua_newtable(L);
    for (int i = 0; i < n; ++i) {
        lua_newtable(L);
        lua_pushstring(L, list[i].name);
        lua_setfield(L, -2, "name");
        lua_pushinteger(L, list[i].size);
        lua_setfield(L, -2, "size");
        lua_pushboolean(L, list[i].dir);
        lua_setfield(L, -2, "dir");
        size_t ln = strlen(list[i].name);
        lua_pushboolean(L, !list[i].dir && ln > 4 &&
                           strcasecmp(list[i].name + ln - 4, ".lua") == 0);
        lua_setfield(L, -2, "lua");
        lua_rawseti(L, -2, i + 1);
    }
    heap_caps_free(list);
    return 1;
}

static int l_fs_read(lua_State *L)
{
    const char *p = luaL_checkstring(L, 1);
    char full[176];
    if (!path_ok(L, p, full, sizeof(full))) {
        return 2;
    }
    char *buf = heap_caps_malloc(ADDON_SCRIPT_MAX, MALLOC_CAP_SPIRAM);
    if (!buf) {
        lua_pushnil(L);
        lua_pushstring(L, "no memory");
        return 2;
    }
    size_t len = 0;
    bool ok = flashfs_read_file(p, buf, ADDON_SCRIPT_MAX, &len);
    if (ok) {
        lua_pushlstring(L, buf, len);
        heap_caps_free(buf);
        return 1;
    }
    heap_caps_free(buf);
    lua_pushnil(L);
    lua_pushstring(L, "read failed");
    return 2;
}

static int l_fs_write(lua_State *L)
{
    return deny_ro(L);
}

static int l_fs_size(lua_State *L)
{
    const char *p = luaL_checkstring(L, 1);
    char full[176];
    if (!path_ok(L, p, full, sizeof(full))) {
        return 2;
    }
    lua_pushinteger(L, flashfs_size(p));
    return 1;
}

static int l_fs_remove(lua_State *L)
{
    return deny_ro(L);
}

static int l_fs_mkdir(lua_State *L)
{
    return deny_ro(L);
}

/* ------------------------------------------------------------- 입력/시간 */

static const char *ev_name(int code)
{
    switch (code) {
    case ADDON_IN_LEFT:  return "left";
    case ADDON_IN_RIGHT: return "right";
    case ADDON_IN_CLICK: return "click";
    case ADDON_IN_LONG:  return "long";
    default:             return NULL;
    }
}

static int l_poll_input(lua_State *L)
{
    int code;
    if (!addons_take_input(&code)) {
        lua_pushnil(L);
        return 1;
    }
    lua_pushstring(L, ev_name(code));
    lua_pushinteger(L, code == ADDON_IN_LEFT ? -1
                      : code == ADDON_IN_RIGHT ? 1 : 0);
    return 2;
}

static int l_input_text(lua_State *L)
{
    if (!ctx(L)->app) {
        return deny_app(L);
    }
    /* 펌웨어 공용 4x10 쿼티 키보드를 그대로 쓴다:
       소문자/대문자(aA), 기호(!@#), DEL, SPC, OK, 길게 누르면 취소. */
    const char *prompt = lua_isstring(L, 1) ? lua_tostring(L, 1) : "TEXT";
    const char *def = lua_isstring(L, 2) ? lua_tostring(L, 2) : "";

    ui_keypad_t kp;
    memset(&kp, 0, sizeof(kp));
    kp.title = prompt;
    kp.subtitle = NULL;
    snprintf(kp.text, sizeof(kp.text), "%s", def);
    kp.len = (int)strlen(kp.text);
    kp.cursor = 0;

    for (;;) {
        ui_draw_keypad(&kp);
        display_flush();

        int code;
        if (!addons_wait_input(&code, 60000)) {
            lua_pushnil(L);          /* 시간 초과 = 취소 */
            return 1;
        }
        if (code == ADDON_IN_LONG) {
            lua_pushnil(L);          /* 취소 */
            return 1;
        }
        if (code == ADDON_IN_LEFT) {
            kp.cursor = (kp.cursor + UI_KEY_COUNT - 1) % UI_KEY_COUNT;
        } else if (code == ADDON_IN_RIGHT) {
            kp.cursor = (kp.cursor + 1) % UI_KEY_COUNT;
        } else if (code == ADDON_IN_CLICK) {
            int idx = kp.cursor;
            if (idx < 40) {
                char c = ui_keypad_char(idx, kp.shift, kp.sym);
                if (c && kp.len < UI_KEY_TEXT_MAX - 1) {
                    kp.text[kp.len++] = c;
                    kp.text[kp.len] = '\0';
                }
            } else if (idx == UI_KEY_DEL) {
                if (kp.len > 0) {
                    kp.text[--kp.len] = '\0';
                }
            } else if (idx == UI_KEY_SHIFT) {
                kp.shift = !kp.shift;
            } else if (idx == UI_KEY_SYM) {
                kp.sym = !kp.sym;
            } else if (idx == UI_KEY_SPACE) {
                if (kp.len < UI_KEY_TEXT_MAX - 1) {
                    kp.text[kp.len++] = ' ';
                    kp.text[kp.len] = '\0';
                }
            } else if (idx == UI_KEY_OK) {
                lua_pushstring(L, kp.text);
                return 1;
            }
        }
    }
}

static int l_millis(lua_State *L)
{
    lua_pushinteger(L, (lua_Integer)(esp_timer_get_time() / 1000));
    return 1;
}

static int l_sleep(lua_State *L)
{
    int ms = (int)luaL_checkinteger(L, 1);
    if (ms < 0) { ms = 0; }
    if (ms > 600000) { ms = 600000; }
    uint32_t t0 = (uint32_t)(esp_timer_get_time() / 1000);
    while ((uint32_t)(esp_timer_get_time() / 1000) - t0 < (uint32_t)ms) {
        if (addons_exit_requested()) {
            return luaL_error(L, "E_EXIT");
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    return 0;
}

static int l_exit(lua_State *L)
{
    return luaL_error(L, "E_EXIT");
}

static int l_log(lua_State *L)
{
    /* 로그는 파일 대신 펌웨어 로그로만 남긴다(애드온은 /flash 쓰기 금지). */
    const char *msg = luaL_checkstring(L, 1);
    ESP_LOGI("addon", "%s: %s", ctx(L)->file, msg);
    return 0;
}

/* --------------------------------------------------------- 웹 라디오/I2S */

static int l_i2s_setup(lua_State *L)
{
    int bclk = (int)luaL_checkinteger(L, 1);
    int lrck = (int)luaL_checkinteger(L, 2);
    int din = (int)luaL_checkinteger(L, 3);
    int mclk = (int)luaL_optinteger(L, 4, -1);
    int rate = (int)luaL_optinteger(L, 5, 44100);
    lua_pushboolean(L,
                    audio_stream_setup(bclk, lrck, din, mclk, rate) == ESP_OK);
    return 1;
}

static int l_audio_play(lua_State *L)
{
    const char *u = luaL_checkstring(L, 1);
    lua_pushboolean(L, audio_stream_play(u) == ESP_OK);
    return 1;
}

static int l_audio_stop(lua_State *L)
{
    (void)L;
    audio_stream_stop();
    return 0;
}

static int l_audio_volume(lua_State *L)
{
    audio_stream_set_volume((int)luaL_checkinteger(L, 1));
    return 0;
}

static int l_audio_active(lua_State *L)
{
    lua_pushboolean(L, audio_stream_active());
    return 1;
}

/* ------------------------------------------------------------- 네트워크 */
static int l_wifi_on(lua_State *L)
{
    const char *mode = lua_isstring(L, 1) ? lua_tostring(L, 1) : "sta";
    esp_err_t err;
    if (strcasecmp(mode, "ap") == 0) {
        err = wifi_start_ap();
    } else if (wifi_saved_count() > 0) {
        wifi_saved_auto_connect();
        err = ESP_OK;
    } else if (s_wifi_ssid[0]) {
        err = wifi_sta_connect();
    } else {
        err = wifi_start_ap();   /* 저장된 AP 가 없으면 AP 로 연다 */
    }
    lua_pushboolean(L, err == ESP_OK);
    return 1;
}

static int l_wifi_off(lua_State *L)
{
    (void)L;
    wifi_off();
    lua_pushboolean(L, true);
    return 1;
}

static int l_wifi_status(lua_State *L)
{
    lua_newtable(L);
    lua_pushstring(L, s_wifi_mode == 1 ? "ap"
                      : s_wifi_mode == 2 ? "sta" : "off");
    lua_setfield(L, -2, "mode");
    lua_pushstring(L, s_wifi_ssid);
    lua_setfield(L, -2, "ssid");
    lua_pushstring(L, s_sta_ip);
    lua_setfield(L, -2, "ip");
    lua_pushinteger(L, s_wifi_rssi);
    lua_setfield(L, -2, "rssi");
    return 1;
}

static int l_http_get(lua_State *L)
{
    const char *url = luaL_checkstring(L, 1);
    int cap = lua_isnumber(L, 2) ? (int)lua_tointeger(L, 2) : 4096;
    if (cap < 64) { cap = 64; }
    if (cap > 16384) { cap = 16384; }
    if (s_wifi_mode == 0) {
        lua_pushnil(L);
        lua_pushstring(L, "Wi-Fi is off");
        return 2;
    }
    char *buf = heap_caps_malloc((size_t)cap + 1, MALLOC_CAP_SPIRAM);
    if (!buf) {
        lua_pushnil(L);
        lua_pushstring(L, "no memory");
        return 2;
    }
    esp_http_client_config_t cfg = {
        .url = url,
        .timeout_ms = 8000,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .buffer_size = 1024,
    };
    esp_http_client_handle_t cl = esp_http_client_init(&cfg);
    if (!cl) {
        heap_caps_free(buf);
        lua_pushnil(L);
        lua_pushstring(L, "bad URL");
        return 2;
    }
    int got = 0;
    char why[24] = "";
    esp_err_t err = esp_http_client_open(cl, 0);
    if (err == ESP_OK) {
        esp_http_client_fetch_headers(cl);
        int r;
        while (got < cap && (r = esp_http_client_read(cl, buf + got,
                                                      cap - got)) > 0) {
            got += r;
        }
        esp_http_client_close(cl);
    } else {
        snprintf(why, sizeof(why), "open failed (%d)", (int)err);
    }
    int status = esp_http_client_get_status_code(cl);
    esp_http_client_cleanup(cl);
    buf[got] = '\0';
    lua_pushlstring(L, buf, (size_t)got);
    lua_pushinteger(L, status);
    /* 세 번째 값: 실패 사유 (성공이면 nil). 두 값만 쓰던 스크립트도 그대로 돈다. */
    if (status == 200 && got > 0) {
        lua_pushnil(L);
    } else if (why[0]) {
        lua_pushstring(L, why);
    } else if (status != 200) {
        lua_pushfstring(L, "http %d", status);
    } else {
        lua_pushstring(L, "empty body");
    }
    heap_caps_free(buf);
    return 3;
}

/* ------------------------------------------------------------- 등록 */

static const luaL_Reg s_radio_funcs[] = {
    {"get_freq", l_get_freq}, {"set_freq", l_set_freq},
    {"get_band", l_get_band}, {"get_band_name", l_get_band_name},
    {"set_band", l_set_band},
    {"get_mode", l_get_mode}, {"set_mode", l_set_mode},
    {"get_vol", l_get_vol}, {"set_vol", l_set_vol},
    {"get_rssi", l_get_rssi}, {"get_snr", l_get_snr},
    {"seek", l_seek},
    {"get_step", l_get_step}, {"set_step", l_set_step},
    {"get_bw", l_get_bw}, {"set_bw", l_set_bw},
    {"get_bfo", l_get_bfo}, {"set_bfo", l_set_bfo},
    {"scan_ats", l_scan_ats},
    {"get_mute", l_get_mute}, {"set_mute", l_set_mute},
    {"get_agc", l_get_agc}, {"set_agc", l_set_agc},
    {"get_avc", l_get_avc}, {"set_avc", l_set_avc},
    {"get_softmute", l_get_softmute}, {"set_softmute", l_set_softmute},
    {"get_deemph", l_get_deemph}, {"set_deemph", l_set_deemph},
    {"get_stereo", l_get_stereo}, {"set_stereo", l_set_stereo},
    {"get_rds", l_get_rds}, {"get_batt", l_get_batt},
    {"preset_count", l_preset_count}, {"preset_get", l_preset_get},
    {"preset_save", l_preset_save}, {"preset_recall", l_preset_recall},
    {"si_get_prop", l_si_get_prop}, {"si_set_prop", l_si_set_prop},
    {"get_brightness", l_get_brightness}, {"set_brightness", l_set_brightness},
    {"get_theme", l_get_theme}, {"set_theme", l_set_theme},
    {"save_settings", l_save_settings}, {"power_off", l_power_off},
    {"gpio_mode", l_gpio_mode}, {"gpio_read", l_gpio_read},
    {"gpio_write", l_gpio_write},
    {"i2c_write", l_i2c_write}, {"i2c_read", l_i2c_read},
    {"fs_list", l_fs_list}, {"fs_read", l_fs_read}, {"fs_write", l_fs_write},
    {"fs_append", l_fs_write}, {"fs_size", l_fs_size},
    {"fs_remove", l_fs_remove}, {"fs_mkdir", l_fs_mkdir},
    {"poll_input", l_poll_input}, {"input_text", l_input_text},
    {"millis", l_millis}, {"sleep", l_sleep}, {"exit", l_exit},
    {"log", l_log},
    {"i2s_setup", l_i2s_setup}, {"audio_play", l_audio_play},
    {"audio_stop", l_audio_stop}, {"audio_volume", l_audio_volume},
    {"audio_active", l_audio_active},
    {"wifi_status", l_wifi_status}, {"http_get", l_http_get},
    {"wifi_on", l_wifi_on}, {"wifi_off", l_wifi_off},
    {"clear", l_clear}, {"rect", l_rect}, {"text", l_text},
    {"line", l_line}, {"pixel", l_pixel}, {"circle", l_circle},
    {"fill_circle", l_fill_circle}, {"toast", l_toast}, {"flush", l_flush},
    {"rgb", l_rgb},
    {NULL, NULL}
};

static void register_mr(lua_State *L)
{
    luaL_newlib(L, s_radio_funcs);

    lua_pushinteger(L, UI_BG);       lua_setfield(L, -2, "COLOR_BG");
    lua_pushinteger(L, UI_PANEL);    lua_setfield(L, -2, "COLOR_CARD");
    lua_pushinteger(L, UI_CELL);     lua_setfield(L, -2, "COLOR_CHIP");
    lua_pushinteger(L, UI_FG);       lua_setfield(L, -2, "COLOR_TEXT");
    lua_pushinteger(L, UI_MUTED);    lua_setfield(L, -2, "COLOR_TEXT2");
    lua_pushinteger(L, UI_LINE);     lua_setfield(L, -2, "COLOR_TEXT3");
    lua_pushinteger(L, UI_ACC);      lua_setfield(L, -2, "COLOR_ACCENT");
    lua_pushinteger(L, UI_LINE);     lua_setfield(L, -2, "COLOR_LINE");
    lua_pushinteger(L, UI_TRACK);    lua_setfield(L, -2, "COLOR_TRACK");
    lua_pushinteger(L, UI_OK);       lua_setfield(L, -2, "COLOR_GREEN");
    lua_pushinteger(L, UI_WARN);     lua_setfield(L, -2, "COLOR_ORANGE");
    lua_pushinteger(L, UI_RED);      lua_setfield(L, -2, "COLOR_RED");
    lua_pushinteger(L, 0xFFFF);      lua_setfield(L, -2, "COLOR_WHITE");
    lua_pushinteger(L, 0x0000);      lua_setfield(L, -2, "COLOR_BLACK");
    lua_pushinteger(L, UI_W);        lua_setfield(L, -2, "SCREEN_W");
    lua_pushinteger(L, UI_H);        lua_setfield(L, -2, "SCREEN_H");

    lua_setglobal(L, "mr");
}

lua_State *mr_lua_new(bool app, const char *file, bool root)
{
    lua_State *L = lua_newstate(psram_alloc, NULL);
    if (!L) {
        snprintf(s_err, sizeof(s_err), "E_MEM: cannot create Lua state");
        return NULL;
    }
    mr_ctx_t *c = heap_caps_calloc(1, sizeof(mr_ctx_t), LUA_MEM_CAPS);
    if (!c) {
        lua_close(L);
        return NULL;
    }
    c->app = app;
    c->root = root;
    c->budget = LUA_MAX_INSTRUCTIONS;
    snprintf(c->file, sizeof(c->file), "%s", file ? file : "addon.lua");
    *(mr_ctx_t **)lua_getextraspace(L) = c;

    luaL_requiref(L, LUA_GNAME, luaopen_base, 1);
    lua_pop(L, 1);
    luaL_requiref(L, LUA_TABLIBNAME, luaopen_table, 1);
    lua_pop(L, 1);
    luaL_requiref(L, LUA_STRLIBNAME, luaopen_string, 1);
    lua_pop(L, 1);
    luaL_requiref(L, LUA_MATHLIBNAME, luaopen_math, 1);
    lua_pop(L, 1);
    luaL_requiref(L, LUA_UTF8LIBNAME, luaopen_utf8, 1);
    lua_pop(L, 1);
    register_mr(L);
    lua_sethook(L, hook_count, LUA_MASKCOUNT, 20000);

    s_L = L;
    s_ctx = c;
    return L;
}

const char *mr_lua_exec(lua_State *L, const char *src, size_t len,
                        const char *chunk)
{
    s_err[0] = '\0';
    reset_budget(L);
    int rc = luaL_loadbufferx(L, src, len, chunk ? chunk : "=addon", "t");
    if (rc != LUA_OK) {
        snprintf(s_err, sizeof(s_err), "E_SYNTAX: %s",
                 lua_tostring(L, -1) ? lua_tostring(L, -1) : "load failed");
        lua_pop(L, 1);
        return s_err;
    }
    reset_budget(L);
    rc = lua_pcall(L, 0, 0, 0);
    if (rc != LUA_OK) {
        const char *e = lua_tostring(L, -1);
        if (e && strstr(e, "E_EXIT")) {
            lua_pop(L, 1);
            return NULL;
        }
        snprintf(s_err, sizeof(s_err), "E_RUNTIME: %s", e ? e : "error");
        lua_pop(L, 1);
        return s_err;
    }
    return NULL;
}

const char *mr_lua_call_main(lua_State *L)
{
    reset_budget(L);
    lua_getglobal(L, "main");
    if (!lua_isfunction(L, -1)) {
        lua_pop(L, 1);
        return NULL;
    }
    int rc = lua_pcall(L, 0, 0, 0);
    if (rc != LUA_OK) {
        const char *e = lua_tostring(L, -1);
        if (e && strstr(e, "E_EXIT")) {
            lua_pop(L, 1);
            return NULL;
        }
        snprintf(s_err, sizeof(s_err), "E_RUNTIME: %s", e ? e : "error");
        lua_pop(L, 1);
        return s_err;
    }
    return NULL;
}

void mr_lua_close(lua_State *L)
{
    if (!L) {
        return;
    }
    mr_ctx_t *c = *(mr_ctx_t **)lua_getextraspace(L);
    lua_close(L);
    if (c) {
        heap_caps_free(c);
    }
    if (s_L == L) {
        s_L = NULL;
        s_ctx = NULL;
    }
}
