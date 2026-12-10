/*
 * SPDX-License-Identifier: MIT
 *
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * Encoder / button input handling.
 *
 * This source file is licensed under the MIT License.
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include <time.h>
#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_heap_caps.h"
#include "esp_check.h"
#include "esp_task_wdt.h"
#include "esp_sleep.h"
#include "esp_pm.h"
#include "esp_wifi.h"
#include "esp_wifi_default.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_netif_sntp.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_littlefs.h"
#include "driver/i2c_master.h"
#include "driver/gpio.h"

#include "board.h"
#include "si4732.h"
#include "si4732_patch.h"
#include "band.h"
#include "display.h"
#include "ui.h"
#include "splash.h"
#include "encoder.h"
#include "audio.h"
#include "storage.h"
#include "battery.h"
#include "rds.h"
#include "app.h"
#include "menu_data.h"
#include "mod_runtime.h"
#include "ui_runtime.h"
#include "decode.h"
#include "weather.h"
#include "hmi.h"
#include "ui_shell.h"
#include "addons.h"
#include "ui_files.h"
#include "ui_addons.h"
#include "ui_lang.h"
#include "wifi_ui.h"

static int freq_digit_count(void)
{
    uint32_t v = (s_ui.mode == RADIO_MODE_FM) ? s_ui.freq_hz / 10000u
                                              : s_ui.freq_hz / 1000u;
    int n = 1;
    while (v >= 10u) {
        v /= 10u;
        n++;
    }
    return n;
}

static uint32_t digit_step_hz(void)
{
    uint32_t step = (s_ui.mode == RADIO_MODE_FM) ? 10000u : 1000u;
    for (int i = 0; i < s_digit_place; ++i) {
        if (step > 100000000u / 10u) {
            break;
        }
        step *= 10u;
    }
    return step;
}

/* --------------------------------------------------------- 입력 처리 */

void tune_commit(uint32_t now)
{
    if (s_seeking || s_ats == ATS_SEEK) {
        s_pending_steps = 0;
        return;
    }
    if (s_pending_steps == 0) {
        return;
    }
    if ((now - s_last_tune_ms) < TUNE_COALESCE_MS) {
        return;
    }
    int32_t steps = s_pending_steps;
    s_pending_steps = 0;
    s_last_tune_ms = now;

    uint32_t step = eff_step_hz();
    uint32_t base = band_snap_freq(s_ui.band_idx, s_ui.freq_hz, step);
    s_ui.freq_hz = band_step_freq(s_ui.band_idx, base, steps, step);
    if (radio_tune() != ESP_OK) {
        ESP_LOGW(TAG, "tune failed, retrying");
    }
    s_freq_dirty = true;
    s_ui.preset_slot = preset_index_for_freq(s_ui.freq_hz, s_ui.band_idx);
    s_ui.ats_slot = ats_index_for_freq(s_ui.freq_hz, s_ui.band_idx);
    s_tune_save_pending = true;
    s_tune_save_ms = now;
}

/* BLE 원격 제어용: 스텝 단위 즉시 튜닝 (엔코더 코얼레싱 없이) */
void remote_tune_step(int steps)
{
    if (steps == 0 || !s_radio_ok || s_seeking || s_ats == ATS_SEEK) {
        return;
    }
    uint32_t now = now_ms();
    uint32_t step = eff_step_hz();
    uint32_t base = band_snap_freq(s_ui.band_idx, s_ui.freq_hz, step);
    s_ui.freq_hz = band_step_freq(s_ui.band_idx, base, steps, step);
    if (radio_tune() != ESP_OK) {
        ESP_LOGW(TAG, "remote tune failed");
    }
    s_freq_dirty = true;
    s_ui.preset_slot = preset_index_for_freq(s_ui.freq_hz, s_ui.band_idx);
    s_ui.ats_slot = ats_index_for_freq(s_ui.freq_hz, s_ui.band_idx);
    s_tune_save_pending = true;
    s_tune_save_ms = now;
    if (s_hmi == HMI_TUNE) {
        ui_draw_radio_freq(&s_ui);
    }
}

/* 메인 화면 상단 칩 선택 (0=튜닝, 1..5=칩). v1 과 같은 짧은 누름 동작. */
static void tile_focus_adjust(int d)
{
    int slot = mode_slot(s_ui.mode);
    if (s_quick_cursor != 5) {
        s_vol_osd = false;
    }
    switch (s_quick_cursor) {
    case 1: {  /* BAND */
        int n = (int)band_count;
        set_band((s_ui.band_idx + d + n) % n);
        break;
    }
    case 2: {  /* MODE */
        int n = (band_table[s_ui.band_idx].default_mode == RADIO_MODE_FM)
                    ? 1 : 3;
        int cur = opt_sel(HMI_MENU, RM_MODE);
        opt_apply(HMI_MENU, RM_MODE, (cur + d + n) % n);
        break;
    }
    case 3: {  /* BW */
        int n = bw_max() + 1;
        int cur = opt_sel(HMI_MENU, RM_BW);
        opt_apply(HMI_MENU, RM_BW, (cur + d + n) % n);
        break;
    }
    case 4: {  /* STEP */
        int n = step_count(slot) + 1;
        int cur = opt_sel(HMI_MENU, RM_STEP);
        opt_apply(HMI_MENU, RM_STEP, (cur + d + n) % n);
        break;
    }
    case 5: {  /* VOL: 상단 가로 슬라이더 오버레이 */
        int32_t v = accel_counts(d);
        if (v == 0) { v = d; }
        audio_change_volume((int8_t)(v > 127 ? 127 : (v < -127 ? -127 : v)));
        s_ui.volume = audio_get_volume();
        s_vol_ms = now_ms();
        s_vol_osd = true;
        mark_change();
        if (s_hmi != HMI_VOL && s_hmi != HMI_BRT) {
            slider_volume_draw(&s_ui);
            s_nav_ms = now_ms();
            return;
        }
        break;
    }
    default:
        break;
    }
    s_nav_ms = now_ms();
    ui_draw_all(&s_ui);
}

void on_encoder(int d)
{
    if (d == 0) {
        return;
    }
    /* 실행 중인 애드온이 입력을 가져간다 */
    if (addons_capture_input()) {
        addons_input(d > 0 ? ADDON_IN_RIGHT : ADDON_IN_LEFT);
        return;
    }
    /* 애니메이션 중이면 입력 즉시 중단하고 최종 화면으로 간다.
       단 메뉴(HMI_MENU)는 여기서 취소하면 shell_move 가 "애니메이션 중"을
       감지하지 못해 부분 갱신만 해 화면이 깨진다. 메뉴는 shell_move 가
       취소와 전체 재드로우를 함께 처리한다. */
    if (s_hmi != HMI_MENU) {
        anim_cancel();
    }
    uint32_t now = now_ms();
    s_last_input_ms = now;
    if (s_screen_off) {
        s_screen_off = false;
        brightness_apply();
        return;
    }
    if ((int32_t)(now - s_input_lock) < 0) {
        return;
    }
    if (s_hmi == HMI_TUNE && s_quick_cursor > 0) {
        tile_focus_adjust(d);
        return;
    }
    if (s_hmi == HMI_TUNE && !s_seeking && s_radio_ok && s_ats != ATS_SEEK) {
        bool pressed = gpio_get_level((gpio_num_t)BOARD_ENC_PUSH_GPIO) == 0;
        if (pressed) {
            int n = freq_digit_count();
            if (!s_digit_mode) {
                s_digit_mode = true;
                s_digit_place = 0;
            }
            s_digit_swallow = true;
            if (n > 0) {
                s_digit_place = wrap(s_digit_place - d, n);
            }
            ui_draw_radio_freq(&s_ui);
            return;
        }
        if (s_digit_mode) {
            int n = freq_digit_count();
            if (s_digit_place >= n) {
                s_digit_place = n - 1;
            }
            int32_t steps = accel_counts(d);
            uint32_t step = digit_step_hz();
            uint32_t base = band_snap_freq(s_ui.band_idx, s_ui.freq_hz, step);
            s_ui.freq_hz = band_step_freq(s_ui.band_idx, base, steps, step);
            if (s_digit_place >= freq_digit_count()) {
                s_digit_place = freq_digit_count() - 1;
            }
            if (radio_tune() != ESP_OK) {
                ESP_LOGW(TAG, "digit tune failed");
            }
            s_freq_dirty = true;
            s_ui.preset_slot = preset_index_for_freq(s_ui.freq_hz,
                                                     s_ui.band_idx);
            s_ui.ats_slot = ats_index_for_freq(s_ui.freq_hz, s_ui.band_idx);
            s_tune_save_pending = true;
            s_tune_save_ms = now;
            ui_draw_radio_freq(&s_ui);
            return;
        }
    }
    switch (s_hmi) {
    case HMI_TUNE:
        if (s_seeking || !s_radio_ok || s_ats == ATS_SEEK) {
            break;
        }
        s_pending_steps += accel_counts(d);
        if ((now - s_last_tune_ms) >= TUNE_COALESCE_MS) {
            tune_commit(now);
            ui_draw_radio_freq(&s_ui);
        }
        break;
    case HMI_VOL:
        s_vol_ms = now;
        {
            int v = accel_counts(d);
            audio_change_volume((int8_t)((v > 127) ? 127 : (v < -127 ? -127 : v)));
        }
        s_ui.volume = audio_get_volume();
        slider_volume_draw(&s_ui);
        mark_change();
        break;
    case HMI_BRT: {
        s_vol_ms = now;
        int v = accel_counts(d);
        int lv = (int)s_brightness + v;
        if (lv < 1) { lv = 1; }
        if (lv > 100) { lv = 100; }
        s_brightness = (uint8_t)lv;
        s_auto_bright = false;
        brightness_apply();
        mark_change();
        slider_bright_draw();
        break;
    }
    case HMI_CLOCK:
        s_nav_ms = now;
        weather_set_mode(!s_weather_mode);
        mark_change();
        break;
    case HMI_WEATHER:
        s_nav_ms = now;
        weather_page_move(d);
        break;
    case HMI_SCAN:
        if (s_spec_done && s_spec_count > 0) {
            s_spec_cursor = wrap(s_spec_cursor + d, s_spec_count);
            s_ui.freq_hz = s_spec_min +
                           (uint32_t)s_spec_cursor * s_spec_step;
            if (s_ui.freq_hz > s_spec_max) {
                s_ui.freq_hz = s_spec_max;
            }
            s_spec_freq = s_ui.freq_hz;
            seek_tune(s_spec_freq);
            s_ui.preset_slot = preset_index_for_freq(s_ui.freq_hz,
                                                     s_ui.band_idx);
            ui_draw_spectrum(&s_ui, band_table[s_spec_band].name, s_spec_min,
                             s_spec_max, s_spec_rssi, s_spec_snr,
                             s_spec_count, s_spec_count, s_spec_cursor, true);
        }
        break;
    case HMI_MENU:
        s_nav_ms = now;
        shell_move(d);
        break;
    case HMI_FILES:
        s_nav_ms = now;
        files_move(d);
        break;
    case HMI_FILES_CONFIRM:
        s_nav_ms = now;
        files_confirm_move(d);
        break;
    case HMI_FILES_VIEW:
        s_nav_ms = now;
        files_view_move(d);
        break;
    case HMI_FILES_LUA:
        s_nav_ms = now;
        files_lua_move(d);
        break;
    case HMI_ADDON_SET:
        s_nav_ms = now;
        addons_settings_move(d);
        break;
    case HMI_LANG:
        s_nav_ms = now;
        lang_move(d);
        break;
    case HMI_LUA:
        break;
    case HMI_SET:
        break;
    case HMI_OPT:
        s_nav_ms = now;
        options_move(d);
        break;
    case HMI_DECODE:
        /* 리스트 화면(FT8/FT4/WSPR/JS8)에서는 회전이 항목 선택, 나머지
           모드에서는 주파수 튜닝이다. */
        if (decode_mode_is_list()) {
            if (decode_detail_open()) {
                decode_detail_move(d);
            } else {
                decode_result_move(d);
            }
            s_nav_ms = now;
            ui_decode_refresh();
            break;
        }
        if (s_seeking || !s_radio_ok || s_ats == ATS_SEEK) {
            break;
        }
        s_pending_steps += accel_counts(d);
        if ((now - s_last_tune_ms) >= TUNE_COALESCE_MS) {
            tune_commit(now);
            /* The decoder owns the screen: refresh its header only, never the
               radio panel underneath. */
            ui_decode_refresh();
        }
        break;
    case HMI_DECODE_CFG:
        s_nav_ms = now;
        decode_cfg_move(d);
        break;
    case HMI_DECODE_MENU:
        s_nav_ms = now;
        decode_menu_move(d);
        break;
    case HMI_SEEK: {
        if (!s_radio_ok) {
            break;
        }
        bool pressed = gpio_get_level((gpio_num_t)BOARD_ENC_PUSH_GPIO) == 0;
        if (pressed || band_is_ssb(s_ui.mode)) {
            /* ats-mini와 동일: 시크 모드에서도 눌러서 회전하면 수동 튜닝,
               SSB는 시크 대신 가속 스텝 튜닝 */
            if (s_seeking) {
                seek_stop();
            }
            s_pending_steps += accel_counts(d);
            if ((now - s_last_tune_ms) >= TUNE_COALESCE_MS) {
                tune_commit(now);
                ui_draw_radio_freq(&s_ui);
            }
            break;
        }
        if (s_seeking) {
            seek_reverse(d > 0);
            break;
        }
        seek_start(d > 0);
        break;
    }
    case HMI_WIFIAPP:
        s_nav_ms = now;
        wifi_app_move(d);
        break;
    case HMI_WIFI_SAVED:
        s_nav_ms = now;
        wifi_saved_move(d);
        break;
    case HMI_SCANNING:
        break;
    case HMI_WIFISCAN:
        s_nav_ms = now;
        scan_list_move(d);
        break;
    case HMI_KEYPAD:
        s_nav_ms = now;
        keypad_move(d);
        break;
    case HMI_TIMESET:
        s_nav_ms = now;
        timeset_move(d);
        break;
    case HMI_FAV:
        s_nav_ms = now;
        fav_move(d);
        break;
    case HMI_ATS_LIST:
        s_nav_ms = now;
        ats_list_move(d);
        break;
    case HMI_EIBI:
        s_nav_ms = now;
        s_eibi_cursor = (s_eibi_cursor + (d > 0 ? 1 : -1) + 2) % 2;
        ui_draw_eibi_app(s_eibi_cursor, eibi_available(),
                         eibi_record_count());
        break;
    case HMI_EIBI_VIEW: {
        s_nav_ms = now;
        int total = eibi_record_count();
        if (total > 0 && d != 0) {
            int a = accel_counts(d);
            if (a == 0) {
                a = (d > 0) ? 1 : -1;
            }
            int top = s_eibi_view_top + a * 5;
            if (top >= total) {
                top = 0;
            } else if (top < 0) {
                top = ((total - 1) / 5) * 5;
            }
            s_eibi_view_top = top;
            s_eibi_view_cur = top;
            ui_draw_eibi_view(s_eibi_view_cur, s_eibi_view_top, total);
        }
        break;
    }
    case HMI_SPLASH:
        s_nav_ms = now;
        s_splash_cursor = wrap(s_splash_cursor + d, 4);
        ui_draw_splash_app(s_splash_cursor, s_splash.on, s_splash.mode,
                           s_splash.callsign, s_splash.welcome);
        break;
    case HMI_ABOUT:
        s_nav_ms = now;
        about_page_move(d);
        break;
    case HMI_EIBI_CONFIRM:
        s_nav_ms = now;
        s_eibi_yes = !s_eibi_yes;
        ui_draw_confirm("EIBI DOWNLOAD", "Download schedule now?",
                        s_eibi_yes);
        break;
    case HMI_BLE_RST_CONFIRM:
        s_nav_ms = now;
        s_ble_rst_yes = !s_ble_rst_yes;
        ui_draw_confirm("BLE RESET",
                        "Erase paired devices? Cannot be undone.",
                        s_ble_rst_yes);
        break;
    case HMI_EIBI_DL:
        break;
    }
}

void on_button(bool long_press)
{
    if (addons_capture_input()) {
        addons_input(long_press ? ADDON_IN_LONG : ADDON_IN_CLICK);
        return;
    }
    uint32_t now = now_ms();
    /* HOLD 진행 링이 떠 있었어도 이제 버튼이 떨어졌으므로 화면을 그린다 */
    s_hold_ring = false;
    s_last_input_ms = now;
    s_nav_ms = now;
    if (s_screen_off) {
        s_screen_off = false;
        brightness_apply();
        return;
    }
    if ((int32_t)(now - s_input_lock) < 0) {
        return;
    }
    if (s_digit_mode) {
        if (s_digit_swallow) {
            s_digit_swallow = false;
        } else {
            s_digit_mode = false;
            ui_draw_radio_freq(&s_ui);
        }
        return;
    }
    if (s_hmi == HMI_FAV) {
        if (long_press) {
            fav_long();
        } else {
            fav_apply();
        }
        return;
    }
    if (s_hmi == HMI_ATS_LIST) {
        if (long_press) {
            ats_list_long();
        } else {
            ats_list_apply();
        }
        return;
    }
    if (s_hmi == HMI_EIBI) {
        if (long_press) {
            page_set();
        } else if (s_eibi_cursor == 0) {
            open_eibi_confirm();
        } else {
            open_eibi_view();
        }
        return;
    }
    if (s_hmi == HMI_EIBI_VIEW) {
        (void)long_press;
        open_eibi_app();
        return;
    }
    if (s_hmi == HMI_SPLASH) {
        if (long_press) {
            page_set();
            return;
        }
        if (s_splash_cursor == 0) {
            s_splash.on = s_splash.on ? 0 : 1;
            storage_save_splash(&s_splash);
        } else if (s_splash_cursor == 1) {
            s_splash.mode = s_splash.mode ? 0 : 1;
            storage_save_splash(&s_splash);
        } else if (s_splash_cursor == 2) {
            open_splash_keypad(0);
            return;
        } else {
            open_splash_keypad(1);
            return;
        }
        ui_draw_splash_app(s_splash_cursor, s_splash.on, s_splash.mode,
                           s_splash.callsign, s_splash.welcome);
        return;
    }
    if (s_hmi == HMI_EIBI_CONFIRM) {
        if (long_press) {
            open_eibi_app();
        } else if (s_eibi_yes) {
            eibi_app_action();
        } else {
            open_eibi_app();
        }
        return;
    }
    if (s_hmi == HMI_BLE_RST_CONFIRM) {
        if (!long_press && s_ble_rst_yes) {
            ble_rst_apply();
        } else {
            page_set();
        }
        return;
    }
    if (s_hmi == HMI_ABOUT) {
        page_set();
        return;
    }
    if (s_hmi == HMI_FILES) {
        if (long_press) {
            files_back();
        } else {
            files_press();
        }
        return;
    }
    if (s_hmi == HMI_FILES_CONFIRM) {
        if (long_press) {
            files_open(0);
        } else {
            files_confirm_ok();
        }
        return;
    }
    if (s_hmi == HMI_FILES_VIEW) {
        files_view_back();
        return;
    }
    if (s_hmi == HMI_FILES_LUA) {
        if (long_press) {
            files_lua_back();
        } else {
            files_lua_ok();
        }
        return;
    }
    if (s_hmi == HMI_ADDON_SET) {
        if (long_press) {
            shell_return();
        } else {
            addons_settings_press();
        }
        return;
    }
    if (s_hmi == HMI_LANG) {
        if (long_press) {
            shell_return();
        } else {
            lang_press();
        }
        return;
    }
    if (s_hmi == HMI_EIBI_DL) {
        return;
    }
    if (s_hmi == HMI_TIMESET) {
        if (long_press) {
            timeset_save();
        } else {
            s_ts_field = (s_ts_field + 1) % 5;
            timeset_draw();
        }
        return;
    }
    if (s_hmi == HMI_WIFIAPP) {
        if (long_press) {
            wifi_app_long();
        } else {
            wifi_app_action();
        }
        return;
    }
    if (s_hmi == HMI_WIFI_SAVED) {
        if (long_press) {
            open_wifi_app();
        } else {
            wifi_saved_press();
        }
        return;
    }
    if (s_hmi == HMI_SCANNING) {
        /* 스캔 중에는 롱프레스로만 취소한다 (짧은 클릭은 무시) */
        if (long_press) {
            wifi_scan_cancel();
            open_wifi_app();
        }
        return;
    }
    if (s_hmi == HMI_WIFISCAN) {
        if (long_press) {
            open_wifi_app();
        } else if (s_scan_cursor < (int)s_scan_n) {
            open_keypad(s_scan_ptr[s_scan_cursor]);
        }
        return;
    }
    if (s_hmi == HMI_KEYPAD) {
        if (long_press) {
            /* 키패드를 연 화면으로 정확히 돌아간다 */
            keypad_back();
        } else {
            keypad_act();
        }
        return;
    }
    if (s_hmi == HMI_SEEK) {
        s_hmi = HMI_TUNE;
        s_ui.seek_mode = false;
        s_nav_ms = now;
        if (s_seeking) {
            seek_stop();
        } else {
            ui_draw_all(&s_ui);
        }
        return;
    }
    if (s_hmi == HMI_DECODE) {
        if (long_press) {
            if (decode_detail_open()) {
                decode_detail_close();
            } else {
                decode_menu_open();
                return;
            }
        } else if (decode_mode_is_list()) {
            if (decode_detail_open()) {
                decode_detail_do();
            } else {
                decode_open_detail();
            }
        } else {
            decode_cycle_mode();
        }
        s_nav_ms = now;
        ui_decode_refresh();
        return;
    }
    if (s_hmi == HMI_DECODE_CFG) {
        if (long_press) {
            shell_return();
        } else {
            decode_cfg_press();
        }
        return;
    }
    if (s_hmi == HMI_DECODE_MENU) {
        if (long_press) {
            decode_menu_close();
        } else {
            decode_menu_press();
        }
        return;
    }
    if (s_ats == ATS_SEEK) {
        ats_cancel();
        return;
    }
    if (s_seeking) {
        seek_cancel();
        return;
    }
    switch (s_hmi) {
    case HMI_TUNE:
        if (!long_press && s_vol_osd) {
            /* 상단 볼륨 슬라이더는 클릭으로도 닫힌다 */
            s_vol_osd = false;
            s_nav_ms = now;
            ui_draw_all(&s_ui);
            return;
        }
        if (long_press) {
            /* 길게: 상단 칩 선택을 닫고 5x2 설정 메뉴로 */
            if (s_quick_cursor != 0) {
                s_quick_cursor = 0;
            }
            page_menu();
        } else {
            /* 짧게: BAND -> MODE -> BW -> STEP -> VOL -> 튜닝 */
            s_quick_cursor = (s_quick_cursor + 1) % 6;
            s_nav_ms = now;
            ui_draw_all(&s_ui);
        }
        break;
    case HMI_VOL:
        close_volume();
        break;
    case HMI_BRT:
        s_nav_ms = now;
        shell_return();
        break;
    case HMI_CLOCK:
        app_back();
        break;
    case HMI_WEATHER:
        if (long_press) {
            app_back();
        } else {
            open_weather_keypad();
        }
        break;
    case HMI_SCAN:
        if (s_spec_active) {
            spectrum_scan_cancel();
        } else {
            spectrum_scan_apply();
        }
        break;
    case HMI_MENU:
        s_nav_ms = now;
        shell_press(long_press);
        break;
    case HMI_SET:
        break;
    case HMI_OPT:
        s_nav_ms = now;
        if (long_press && s_opt_page == HMI_MENU &&
            s_opt_item == RM_SQUELCH && s_opt.slider) {
            int sq = mode_dsp_slot(s_ui.mode);
            s_squelch_type[sq] ^= 1;
            s_opt.title = s_squelch_type[sq] ? "SQUELCH SNR" : "SQUELCH RSSI";
            opt_apply(HMI_MENU, RM_SQUELCH, s_opt.value);
            ui_draw_options(&s_opt);
            break;
        }
        options_close(!long_press);
        break;
    case HMI_SEEK:
    case HMI_DECODE:
        break;
    case HMI_WIFIAPP:
    case HMI_SCANNING:
    case HMI_WIFISCAN:
    case HMI_KEYPAD:
        break;
    case HMI_TIMESET:
        break;
    case HMI_FAV:
        break;
    case HMI_ATS_LIST:
        break;
    case HMI_EIBI:
        break;
    case HMI_EIBI_VIEW:
        break;
    case HMI_EIBI_DL:
        break;
    case HMI_EIBI_CONFIRM:
        break;
    case HMI_BLE_RST_CONFIRM:
        break;
    case HMI_SPLASH:
        break;
    case HMI_ABOUT:
        break;
    case HMI_FILES:
    case HMI_FILES_CONFIRM:
    case HMI_FILES_LUA:
    case HMI_ADDON_SET:
    case HMI_LANG:
    case HMI_LUA:
    case HMI_DECODE_CFG:
    case HMI_DECODE_MENU:
    case HMI_WIFI_SAVED:
    case HMI_FILES_VIEW:
        break;
    }
}

/* ---- DBFM 식 홀드 링 (Back) -------------------------------------------
 * 120 ms 를 넘기면 화면 가운데에 링이 나타나고, 450 ms 에 홀드로 확정된다.
 * 링이 덮는 영역은 그리기 직전에 백업해 두고, 짧은 클릭이면 그대로 되돌려
 * 화면을 건드리지 않는다. 백업 버퍼는 부팅 때 PSRAM 에 한 번만 잡는다. */
#define HOLD_RING_X   (UI_W / 2)
#define HOLD_RING_Y   84
#define HOLD_RING_R   26          /* 반지름 24 링 + 2px 여유 */
#define HOLD_SHOW_MS  120
#define HOLD_FIRE_MS  450

static uint16_t *s_ring_backup;
static bool      s_ring_saved;
static bool      s_ring_hold_pending;
static uint32_t  s_ring_hold_ms;

void hold_ring_init(void)
{
    if (!s_ring_backup) {
        s_ring_backup = (uint16_t *)heap_caps_malloc(
            HOLD_RING_R * 2 * HOLD_RING_R * 2 * sizeof(uint16_t),
            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
}

static void hold_ring_save(void)
{
    hold_ring_init();
    if (!s_ring_backup) {
        s_ring_saved = false;
        return;
    }
    s_ring_saved = (display_read_rect(HOLD_RING_X - HOLD_RING_R,
                                      HOLD_RING_Y - HOLD_RING_R,
                                      HOLD_RING_R * 2, HOLD_RING_R * 2,
                                      s_ring_backup) == ESP_OK);
}

static void hold_ring_restore(void)
{
    if (s_ring_saved) {
        display_draw_rgb565(HOLD_RING_X - HOLD_RING_R,
                            HOLD_RING_Y - HOLD_RING_R,
                            HOLD_RING_R * 2, HOLD_RING_R * 2, s_ring_backup);
    }
    s_ring_saved = false;
}

/* pct 0..100. 배경 원 → 테두리 → 골드 진행 아크 → '<' 셰브론 → BACK 라벨 */
static void hold_ring_draw(int pct)
{
    if (pct < 0) { pct = 0; }
    if (pct > 100) { pct = 100; }
    uint16_t accent = (pct > 50) ? UI_GOLD : UI_MUTED;

    display_fill_circle(HOLD_RING_X, HOLD_RING_Y, 24, UI_PANEL);
    display_draw_circle(HOLD_RING_X, HOLD_RING_Y, 24, UI_LINE);
    if (pct > 0) {
        display_draw_arc(HOLD_RING_X, HOLD_RING_Y, 23, 20,
                         (uint16_t)(pct * 359 / 100), UI_GOLD);
    }
    display_draw_line(HOLD_RING_X + 5, HOLD_RING_Y - 7,
                      HOLD_RING_X - 2, HOLD_RING_Y, accent);
    display_draw_line(HOLD_RING_X - 2, HOLD_RING_Y,
                      HOLD_RING_X + 5, HOLD_RING_Y + 7, accent);
    display_draw_text(HOLD_RING_X, HOLD_RING_Y + 14, "BACK",
                      DISPLAY_FONT_TINY, accent, UI_PANEL, DISPLAY_DATUM_MC);
    display_flush();
}

void button_poll(uint32_t now)
{
    static bool raw = false, stable = false;
    static bool long_fired = false;
    static uint32_t raw_ms = 0, press_ms = 0;

    /* 홀드 확정 뒤 링을 한 프레임 더 보여 주고 화면 복구 + Back 실행 */
    if (s_ring_hold_pending && (now - s_ring_hold_ms) >= 40) {
        s_ring_hold_pending = false;
        hold_ring_restore();
        s_hold_ring = false;
        display_flush();
        if (s_digit_mode) {
            s_digit_swallow = false;
        } else {
            on_button(true);
        }
    }

    bool pressed = (gpio_get_level((gpio_num_t)BOARD_ENC_PUSH_GPIO) == 0);
    if (pressed != raw) {
        raw = pressed;
        raw_ms = now;
    }
    if (raw != stable && (now - raw_ms) >= 30) {
        stable = raw;
        if (stable) {
            press_ms = now;
            long_fired = false;
        } else {
            if (!long_fired) {
                /* 짧은 클릭: 링이 떴으면 백업해 둔 픽셀만 되돌린다 */
                if (s_ring_saved) {
                    hold_ring_restore();
                    s_hold_ring = false;
                    display_flush();
                }
                on_button(false);
            }
            long_fired = false;
        }
    }

    if (stable && pressed && !long_fired) {
        uint32_t el = now - press_ms;
        if (el >= HOLD_FIRE_MS) {
            long_fired = true;
            if (s_digit_mode) {
                s_digit_swallow = false;
            } else if (s_hmi != HMI_TUNE) {
                if (!s_ring_saved) {
                    hold_ring_save();
                }
                s_hold_ring = true;
                hold_ring_draw(100);
                s_ring_hold_pending = true;
                s_ring_hold_ms = now;
            } else {
                on_button(true);
            }
        } else if (el >= HOLD_SHOW_MS) {
            /* 메인 라디오 화면(HMI_TUNE)에서는 링을 띄우지 않는다
               (Back 이 아니라 메뉴 열기라서 화면을 가리지 않는다) */
            if (s_hmi != HMI_TUNE) {
                if (!s_ring_saved) {
                    hold_ring_save();
                }
                s_hold_ring = true;
                hold_ring_draw((int)((el - HOLD_SHOW_MS) * 100 /
                                     (HOLD_FIRE_MS - HOLD_SHOW_MS)));
            }
        }
    }
}
