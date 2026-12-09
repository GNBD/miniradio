/*
 * SPDX-License-Identifier: MIT
 *
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * Wi-Fi app screen and scan list UI.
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
#include "esp_log.h"
#include "esp_wifi.h"

#include "display.h"
#include "ui.h"
#include "app.h"
#include "weather.h"
#include "hmi.h"
#include "wifi.h"
#include "ui_wifi.h"
#include "wifi_ui.h"

static uint32_t s_wifi_scan_ms;
static int s_saved_cur;

#define WIFI_UI_SEGS 5

static int list_count(void)
{
    if (s_wifi_mode != 2 && s_wifi_mode != 3) {
        return 0;
    }
    return (int)s_scan_n;
}

static int total_items(void)
{
    return WIFI_UI_SEGS + list_count();
}

static const char *saved_name(int i)
{
    return wifi_saved_ssid(i);
}

static bool saved_secure(int i)
{
    return wifi_saved_pass(i)[0] != '\0';
}

static bool list_saved(int idx)
{
    if (idx < 0 || idx >= (int)s_scan_n) {
        return false;
    }
    return wifi_saved_has(s_scan_ptr[idx]);
}

/* 저장 목록 + 스캔 목록을 한 화면에: 스캔이 우선, 저장됐지만 안 보이는
   SSID 는 뒤에 붙인다. */
static const char *s_extra[8];
static bool s_extra_secure[8];
static int  s_extra_n;

static void build_extra(void)
{
    s_extra_n = 0;
    for (int i = 0; i < wifi_saved_count() && s_extra_n < 8; ++i) {
        bool seen = false;
        for (uint16_t k = 0; k < s_scan_n; ++k) {
            if (strcmp(s_scan_ptr[k], saved_name(i)) == 0) {
                seen = true;
                break;
            }
        }
        if (!seen) {
            s_extra[s_extra_n] = saved_name(i);
            s_extra_secure[s_extra_n] = saved_secure(i);
            ++s_extra_n;
        }
    }
}

void wifi_app_draw(void)
{
    build_extra();
    ui_draw_wifi_page(s_wifi_cursor, s_wifi_mode, s_wifi_ssid,
                      s_sta_connected ? s_sta_ip : "", s_wifi_err,
                      s_scan_ptr, s_scan_secure, s_scan_rssi,
                      (int)s_scan_n, s_scan_top, s_wifi_cursor,
                      s_extra, s_extra_secure, s_extra_n,
                      s_scan_running);
}

void open_wifi_app(void)
{
    s_hmi = HMI_WIFIAPP;
    if (s_wifi_cursor >= total_items()) {
        s_wifi_cursor = 0;
    }
    s_nav_ms = now_ms();
    if (s_wifi_mode == 2 || s_wifi_mode == 3) {
        s_wifi_scan_ms = 0;   /* 화면을 열면 바로 한 번 스캔 */
    }
    wifi_app_draw();
}

void wifi_app_move(int d)
{
    int n = total_items();
    if (n <= 0) {
        return;
    }
    s_wifi_cursor = (s_wifi_cursor + d + n) % n;
    if (s_wifi_cursor >= WIFI_UI_SEGS) {
        int li = s_wifi_cursor - WIFI_UI_SEGS;
        if (li < s_scan_top) {
            s_scan_top = li;
        } else if (li >= s_scan_top + 4) {
            s_scan_top = li - 3;
        }
    }
    wifi_app_draw();
}

static void connect_saved(int i)
{
    if (i < 0 || i >= wifi_saved_count()) {
        return;
    }
    snprintf(s_wifi_ssid, sizeof(s_wifi_ssid), "%s", wifi_saved_ssid(i));
    snprintf(s_wifi_pass, sizeof(s_wifi_pass), "%s", wifi_saved_pass(i));
    if (wifi_sta_connect() == ESP_OK) {
        toast("CONNECTING");
    } else {
        toast("WIFI ERR");
    }
}

static void list_activate(int li)
{
    if (li < 0) {
        return;
    }
    const char *name = NULL;
    bool secure = false;
    if (li < (int)s_scan_n) {
        name = s_scan_ptr[li];
        secure = s_scan_secure[li];
    } else if (li - (int)s_scan_n < s_extra_n) {
        name = s_extra[li - (int)s_scan_n];
        secure = s_extra_secure[li - (int)s_scan_n];
    }
    if (!name) {
        return;
    }
    if (wifi_saved_has(name)) {
        for (int i = 0; i < wifi_saved_count(); ++i) {
            if (strcmp(wifi_saved_ssid(i), name) == 0) {
                connect_saved(i);
                return;
            }
        }
    }
    open_keypad(name);
    (void)secure;
}

static void list_long(int li)
{
    if (li < 0) {
        return;
    }
    const char *name = NULL;
    if (li < (int)s_scan_n) {
        name = s_scan_ptr[li];
    } else if (li - (int)s_scan_n < s_extra_n) {
        name = s_extra[li - (int)s_scan_n];
    }
    if (!name) {
        return;
    }
    for (int i = 0; i < wifi_saved_count(); ++i) {
        if (strcmp(wifi_saved_ssid(i), name) == 0) {
            wifi_saved_remove(i);
            toast("SAVED REMOVED");
            wifi_app_draw();
            return;
        }
    }
    toast("NOT SAVED");
}

void wifi_app_action(void)
{
    if (s_wifi_cursor >= WIFI_UI_SEGS) {
        list_activate(s_wifi_cursor - WIFI_UI_SEGS);
        return;
    }
    switch (s_wifi_cursor) {
    case 0:
        wifi_off();
        s_ui.wifi_state = 0;
        toast("WIFI OFF");
        break;
    case 1:
        if (wifi_start_ap() == ESP_OK) {
            s_ui.wifi_state = 1;
            toast("AP MINI-radio");
        } else {
            toast("WIFI ERR");
        }
        break;
    case 2:
        if (s_wifi_ssid[0]) {
            if (wifi_sta_connect() == ESP_OK) {
                s_ui.wifi_state = 2;
                toast("CONNECTING");
            } else {
                toast("WIFI ERR");
            }
        } else {
            toast("PICK A NETWORK");
            wifi_scan_start();
        }
        break;
    case 3:
        wifi_saved_open();
        return;
    default:
        wifi_scan_start();
        toast("SCANNING");
        break;
    }
    mark_change();
    wifi_app_draw();
}

void wifi_app_long(void)
{
    if (s_wifi_cursor >= WIFI_UI_SEGS) {
        list_long(s_wifi_cursor - WIFI_UI_SEGS);
        return;
    }
    page_set();
}

/* 화면이 열려 있는 동안 15초마다 비동기 스캔. 스캔이 끝나면 저장된
   SSID 로 자동 연결을 시도한다. */
void wifi_app_tick(uint32_t now)
{
    if (s_hmi != HMI_WIFIAPP && s_hmi != HMI_WIFI_SAVED &&
        s_hmi != HMI_SCANNING) {
        return;
    }
    if (s_hmi == HMI_SCANNING) {
        return;
    }
    if (s_wifi_mode != 2 && s_wifi_mode != 3) {
        return;
    }
    if (s_scan_running) {
        return;
    }
    if (s_wifi_scan_ms != 0 && (now - s_wifi_scan_ms) < 15000u) {
        return;
    }
    s_wifi_scan_ms = now;
    wifi_scan_start();
}

void wifi_scan_settled(void)
{
    build_scan_arrays();
    if (s_hmi == HMI_WIFIAPP) {
        wifi_app_draw();
    } else if (s_hmi == HMI_WIFI_SAVED) {
        wifi_saved_draw();
    }
    if ((s_wifi_mode == 2 || s_wifi_mode == 3) && !s_sta_connected) {
        wifi_saved_auto_connect();
    }
}

void start_scan_page(void)
{
    s_ui.wifi_state = 3;
    s_hmi = HMI_SCANNING;
    s_nav_ms = now_ms();
    s_scan_anim_ms = now_ms();
    ui_draw_wifi_scanning(0);
    wifi_scan_start();
}

void build_scan_arrays(void)
{
    int n = 0;
    for (uint16_t i = 0; i < s_scan_n && n < 16; ++i) {
        if (s_scan_recs[i].ssid[0] == '\0') {
            continue;
        }
        snprintf(s_scan_buf[n], sizeof(s_scan_buf[n]), "%s",
                 (char *)s_scan_recs[i].ssid);
        s_scan_ptr[n] = s_scan_buf[n];
        s_scan_secure[n] = (s_scan_recs[i].authmode != WIFI_AUTH_OPEN);
        s_scan_rssi[n] = s_scan_recs[i].rssi;
        ++n;
    }
    s_scan_n = (uint16_t)n;
}

void scan_list_draw(void)
{
    ui_draw_wifi_list("SELECT NETWORK",
                      "turn: move   press: connect   hold: back",
                      s_scan_ptr, s_scan_secure,
                      s_scan_rssi, (int)s_scan_n, s_scan_cursor, s_scan_top);
}

void open_scan_list(void)
{
    build_scan_arrays();
    if (s_scan_n == 0) {
        toast("NO AP");
        open_wifi_app();
        return;
    }
    s_scan_cursor = 0;
    s_scan_top = 0;
    s_hmi = HMI_WIFISCAN;
    s_nav_ms = now_ms();
    scan_list_draw();
}

void scan_list_move(int d)
{
    int n = (int)s_scan_n;
    s_scan_cursor = wrap(s_scan_cursor + d, n);
    if (s_scan_cursor < s_scan_top) {
        s_scan_top = s_scan_cursor;
    } else if (s_scan_cursor >= s_scan_top + 5) {
        s_scan_top = s_scan_cursor - 4;
    }
    scan_list_draw();
}

/* --------------------------------------------------------- Saved Wi-Fi 화면 */

void wifi_saved_open(void)
{
    s_saved_cur = 0;
    s_hmi = HMI_WIFI_SAVED;
    s_nav_ms = now_ms();
    wifi_saved_draw();
}

void wifi_saved_draw(void)
{
    /* 첫 줄은 Back: 목록 어디서든 그 줄에서 누르면 나간다 (홀드도 Back) */
    const char *names[9];
    bool secure[9];
    int n = wifi_saved_count();
    if (n > 8) {
        n = 8;
    }
    names[0] = "Back";
    secure[0] = false;
    for (int i = 0; i < n; ++i) {
        names[i + 1] = saved_name(i);
        secure[i + 1] = saved_secure(i);
    }
    if (n == 0) {
        names[1] = "NO SAVED NETWORKS";
        secure[1] = false;
        ui_draw_wifi_list("SAVED WI-FI", "press: back   hold: back",
                          names, secure, NULL, 2, s_saved_cur, 0);
        return;
    }
    if (s_saved_cur > n) {
        s_saved_cur = n;
    }
    ui_draw_wifi_list("SAVED WI-FI", "press: connect   hold: back",
                      names, secure, NULL, n + 1, s_saved_cur, 0);
}

void wifi_saved_move(int d)
{
    /* 0 = Back, 1..n = 저장된 네트워크 */
    int n = wifi_saved_count() + 1;
    if (n <= 1) {
        s_saved_cur = 0;
        wifi_saved_draw();
        return;
    }
    s_saved_cur = (s_saved_cur + d + n) % n;
    wifi_saved_draw();
}

void wifi_saved_press(void)
{
    if (s_saved_cur <= 0) {
        open_wifi_app();
        return;
    }
    connect_saved(s_saved_cur - 1);
    wifi_saved_draw();
}
