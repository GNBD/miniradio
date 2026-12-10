/*
 * SPDX-License-Identifier: MIT
 *
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * Home screen pages and app launching.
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
#include "eibi.h"
#include "hmi.h"
#include "ui_shell.h"
#include "ui_files.h"
#include "wifi_ui.h"
#include "ui_queue.h"

void page_radio(void)
{
    s_hmi = HMI_TUNE;
    s_ui.seek_mode = false;
    s_ui.list_mode = false;
    s_nav_ms = now_ms();
    ui_draw_all(&s_ui);
}

void page_menu(void)
{
    s_hold_ring = false;
    s_nav_ms = now_ms();
    s_input_lock = now_ms() + 250;
    shell_open();
}

void page_set(void)
{
    s_nav_ms = now_ms();
    s_input_lock = now_ms() + 250;
    shell_return();
}

void page_redraw(void)
{
    if (s_hmi == HMI_MENU) {
        shell_redraw();
    }
}

/* 현재 HMI 화면 전체를 다시 그린다.
   HOLD 팝업이 지워진 자리를 현재 화면 기준으로 복원할 때 쓴다.
   (ui_draw_all()은 라디오 화면만 그리므로 다른 화면에서 쓰면
   화면이 라디오로 바뀌어 버린다.) */
void page_restore(void)
{
    switch (s_hmi) {
    case HMI_TUNE:
    case HMI_SEEK:
        ui_draw_all(&s_ui);
        break;
    case HMI_DECODE:
        ui_decode_refresh();
        break;
    case HMI_MENU:
        if (!anim_busy()) {
            shell_redraw();
        }
        break;
    case HMI_FAV:
        ui_draw_radio_panel(&s_ui);
        fav_side_draw();
        break;
    case HMI_ATS_LIST:
        ui_draw_radio_panel(&s_ui);
        ats_side_draw();
        break;
    case HMI_OPT:
        ui_draw_options(&s_opt);
        break;
    case HMI_VOL:
        slider_volume_draw(&s_ui);
        break;
    case HMI_BRT:
        slider_bright_draw();
        break;
    case HMI_WIFIAPP:
        wifi_app_draw();
        break;
    case HMI_WIFI_SAVED:
        wifi_saved_draw();
        break;
    case HMI_DECODE_CFG:
        decode_cfg_draw();
        break;
    case HMI_FILES_VIEW:
        files_view_draw();
        break;
    case HMI_SCANNING:
        ui_draw_wifi_scanning(0);
        break;
    case HMI_WIFISCAN:
        scan_list_draw();
        break;
    case HMI_KEYPAD:
        ui_draw_keypad(&s_kp);
        break;
    case HMI_FILES:
    case HMI_FILES_CONFIRM:
        files_open(0);
        break;
    case HMI_FILES_LUA:
        files_lua_redraw();
        break;
    case HMI_SPLASH:
        open_splash_app();
        break;
    case HMI_CLOCK:
        ui_draw_clock(&s_ui);
        break;
    case HMI_WEATHER:
        weather_redraw();
        break;
    case HMI_SCAN:
        ui_draw_spectrum(&s_ui, band_table[s_spec_band].name, s_spec_min,
                         s_spec_max, s_spec_rssi, s_spec_snr, s_spec_count,
                         s_spec_idx, s_spec_cursor, s_spec_done);
        break;
    case HMI_TIMESET:
        timeset_draw();
        break;
    case HMI_EIBI:
        ui_draw_eibi_app(s_eibi_cursor, eibi_available(),
                         eibi_record_count());
        break;
    case HMI_EIBI_VIEW:
        ui_draw_eibi_view(s_eibi_view_cur, s_eibi_view_top,
                          eibi_record_count());
        break;
    case HMI_EIBI_DL:
        ui_draw_eibi_dl(s_eibi_entries, s_eibi_bytes, 0);
        break;
    default:
        break;
    }
    toast_redraw();
}

/* 앱/하위 화면에서 뒤로: 항상 새 5x2 설정 메뉴로 돌아간다.
   (구형 앱 그리드/MORE 화면은 없앴다) */
void app_back(void)
{
    page_menu();
}

void app_open_radio(void)
{
    page_radio();
}

void app_open_clock(void)
{
    s_hold_ring = false;
    s_hmi = HMI_CLOCK;
    s_nav_ms = now_ms();
    ui_draw_clock(&s_ui);
}

void app_open_weather(void)
{
    weather_open();
}

void app_open_decode_mode(int mode)
{
    decode_set_mode(mode);
    app_open_decode();
}

void app_open_decode(void)
{
    s_hold_ring = false;
    decode_start();
    s_nav_ms = now_ms();
    s_toast[0] = '\0';
    /* 주파수 히어로 카드는 그대로 두고 하단만 디코더 오버레이로 덮는다 */
    ui_draw_all(&s_ui);
    s_hmi = HMI_DECODE;
    ui_decode_force_full();
    ui_decode_refresh();
}

void open_volume(bool from_menu)
{
    s_hold_ring = false;
    s_vol_from_menu = from_menu;
    s_hmi = HMI_VOL;
    s_vol_ms = now_ms();
    s_nav_ms = now_ms();
    s_ui.volume = audio_get_volume();
    slider_volume_draw(&s_ui);
}

void open_brightness(void)
{
    s_hold_ring = false;
    s_hmi = HMI_BRT;
    s_vol_ms = now_ms();
    s_nav_ms = now_ms();
    slider_bright_draw();
}

void close_volume(void)
{
    bool from_menu = s_vol_from_menu;
    s_vol_from_menu = false;
    if (from_menu) {
        s_hmi = HMI_MENU;
        s_nav_ms = now_ms();
        shell_redraw();
    } else {
        s_hmi = HMI_TUNE;
        ui_draw_all(&s_ui);
    }
}

void wifi_app_draw(void);
void scan_list_draw(void);

void ui_refresh_top(void)
{
    if (!display_owner_is_current()) {
        ui_req_push(UI_REQ_REDRAW_TOP, 0, NULL);
        return;
    }
    switch (s_hmi) {
    case HMI_TUNE:
    case HMI_SEEK:
        /* 원격/웹 제어: 상태줄 + 상단 5개 알약 + 하단 스트립까지 즉시 갱신 */
        ui_draw_header(&s_ui);
        ui_draw_band_meta(&s_ui);
        ui_draw_status(&s_ui);
        break;
    case HMI_DECODE:
    case HMI_FAV:
    case HMI_ATS_LIST:
        ui_draw_header(&s_ui);
        break;
    case HMI_CLOCK:
        ui_draw_clock(&s_ui);
        break;
    case HMI_WEATHER:
        weather_redraw();
        break;
    case HMI_SCAN:
        ui_draw_spectrum(&s_ui, band_table[s_spec_band].name, s_spec_min,
                         s_spec_max, s_spec_rssi, s_spec_snr, s_spec_count,
                         s_spec_idx, s_spec_cursor, s_spec_done);
        break;
    case HMI_MENU:
        if (!anim_busy()) {
            shell_redraw();
        }
        break;
    case HMI_WIFIAPP:
        wifi_app_draw();
        break;
    case HMI_WIFI_SAVED:
        wifi_saved_draw();
        break;
    case HMI_DECODE_CFG:
        decode_cfg_draw();
        break;
    case HMI_FILES_VIEW:
        files_view_draw();
        break;
    case HMI_WIFISCAN:
        scan_list_draw();
        break;
    case HMI_SCANNING:
        /* 스캔 중에는 스캔 애니메이션을 다시 그린다 (목록이 아님) */
        ui_draw_wifi_scanning(0);
        break;
    case HMI_KEYPAD:
        ui_draw_keypad(&s_kp);
        break;
    case HMI_FILES:
    case HMI_FILES_CONFIRM:
        files_open(0);
        break;
    case HMI_FILES_LUA:
        files_lua_redraw();
        break;
    case HMI_SPLASH:
        open_splash_app();
        break;
    default:
        break;
    }
}
