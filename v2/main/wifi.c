/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * Wi-Fi lifecycle, scan and SNTP integration.
 */
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_check.h"
#include "esp_wifi.h"
#include "esp_wifi_default.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "esp_netif_sntp.h"
#include "esp_heap_caps.h"
#include "nvs.h"
#include "app.h"
#include "wifi.h"

static const char *TAG = "wifi";
static uint8_t s_sta_retry;

#define WIFI_TX_MAX_DBM    14
#define WIFI_TX_MIN_DBM    5
#define WIFI_TX_HYST_MV    25

static int s_tx_dbm = WIFI_TX_MAX_DBM;
static bool s_tx_ps_active;

static int wifi_tx_target(int mv)
{
    if (mv >= 3700) {
        return 14;
    }
    if (mv >= 3650) {
        return 13;
    }
    if (mv >= 3600) {
        return 8;
    }
    return 5;
}

static int wifi_tx_zone_min(int dbm)
{
    switch (dbm) {
    case 14: return 3700;
    case 13: return 3650;
    case 8:  return 3600;
    default: return 0;
    }
}

static void wifi_tx_apply(int dbm)
{
    s_tx_dbm = dbm;
    esp_wifi_set_max_tx_power((int8_t)(dbm * 4));
}

void wifi_update_tx_power(void)
{
    if (!s_wifi_started) {
        return;
    }
    if (!s_power_save) {
        s_tx_ps_active = false;
        wifi_tx_apply(WIFI_TX_MAX_DBM);
        return;
    }

    int mv = s_batt.millivolt;
    if (mv <= 0) {
        s_tx_ps_active = false;
        wifi_tx_apply(WIFI_TX_MAX_DBM);
        return;
    }
    int target = wifi_tx_target(mv);
    if (!s_tx_ps_active) {
        s_tx_ps_active = true;
        wifi_tx_apply(target);
        return;
    }
    if (target < s_tx_dbm) {
        int lo = wifi_tx_zone_min(s_tx_dbm);
        if (mv < lo - WIFI_TX_HYST_MV) {
            wifi_tx_apply(target);
        }
    } else if (target > s_tx_dbm) {
        int lo = wifi_tx_zone_min(target);
        if (mv >= lo + WIFI_TX_HYST_MV) {
            wifi_tx_apply(target);
        }
    }
}
void sntp_start(void);

/* Work that must not run inside the system event task: LittleFS writes and
   SNTP bring-up both need more stack than the event loop is given.  The
   handler only raises a flag and the main loop does the rest. */
static volatile bool s_wifi_save_pending;
static volatile bool s_sntp_pending;

void wifi_pending_work(void)
{
    if (s_wifi_save_pending) {
        s_wifi_save_pending = false;
        wifi_saved_add(s_wifi_ssid, s_wifi_pass);
    }
    if (s_sntp_pending) {
        s_sntp_pending = false;
        sntp_start();
    }
}

void wifi_event_handler(void *arg, esp_event_base_t base,
                               int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT) {
        if (id == WIFI_EVENT_SCAN_DONE) {
            uint16_t n = 0;
            esp_wifi_scan_get_ap_num(&n);
            if (n > 16) {
                n = 16;
            }
            if (n) {
                esp_wifi_scan_get_ap_records(&n, s_scan_recs);
            }
            s_scan_n = n;
            s_scan_done = true;
        } else if (id == WIFI_EVENT_STA_DISCONNECTED) {
            wifi_event_sta_disconnected_t *e =
                (wifi_event_sta_disconnected_t *)data;
            s_sta_connected = false;
            s_wifi_got_ip = false;
            if ((s_wifi_mode == 2 || s_wifi_mode == 3) && s_wifi_ssid[0]) {
                if (e && (e->reason == WIFI_REASON_AUTH_FAIL ||
                          e->reason == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT ||
                          e->reason == WIFI_REASON_AUTH_EXPIRE)) {
                    snprintf(s_wifi_err, sizeof(s_wifi_err), "WRONG PASSWORD");
                } else if (e && e->reason == WIFI_REASON_NO_AP_FOUND) {
                    snprintf(s_wifi_err, sizeof(s_wifi_err), "AP NOT FOUND");
                } else {
                    snprintf(s_wifi_err, sizeof(s_wifi_err), "CONNECT FAILED");
                }
            }
            if ((s_wifi_mode == 2 || s_wifi_mode == 3) && s_wifi_ssid[0] &&
                s_wifi_started) {
                if (s_sta_retry < 5) {
                    s_sta_retry++;
                    esp_wifi_connect();
                } else {
                    s_sta_retry = 0;
                }
            }
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *e = (const ip_event_got_ip_t *)data;
        snprintf(s_sta_ip, sizeof(s_sta_ip), IPSTR, IP2STR(&e->ip_info.ip));
        s_sta_connected = true;
        ESP_LOGI(TAG, "Wi-Fi connected, IP %s", s_sta_ip);
        s_wifi_got_ip = true;
        s_sta_retry = 0;
        s_wifi_err[0] = '\0';
        s_wifi_save_pending = true;
        s_sntp_pending = true;
    }
}

void sntp_start(void)
{
    if (s_sntp_started) {
        return;
    }
    esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
    if (esp_netif_sntp_init(&cfg) == ESP_OK) {
        s_sntp_started = true;
    }
}

esp_err_t wifi_init_once(void)
{
    if (s_wifi_ready) {
        return ESP_OK;
    }
    ESP_RETURN_ON_ERROR(esp_netif_init(), TAG, "netif init");
    esp_err_t e = esp_event_loop_create_default();
    if (e != ESP_OK && e != ESP_ERR_INVALID_STATE) {
        return e;
    }
    esp_netif_create_default_wifi_sta();
    esp_netif_create_default_wifi_ap();

    wifi_init_config_t ic = WIFI_INIT_CONFIG_DEFAULT();
    ESP_RETURN_ON_ERROR(esp_wifi_init(&ic), TAG, "wifi init");
    esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                        &wifi_event_handler, NULL, NULL);
    esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                        &wifi_event_handler, NULL, NULL);
    s_wifi_ready = true;
    return ESP_OK;
}

void wifi_off(void)
{
    if (s_wifi_started) {
        esp_wifi_stop();
        s_wifi_started = false;
    }
    http_stop();
    s_sta_connected = false;
    s_scan_running = false;
    s_scan_done = false;
    s_wifi_mode = 0;
    s_ui.wifi_state = 0;
    s_wifi_err[0] = '\0';
}

esp_err_t wifi_boot(wifi_mode_t mode)
{
    ESP_RETURN_ON_ERROR(wifi_init_once(), TAG, "wifi init");
    if (s_wifi_started) {
        esp_wifi_stop();
        s_wifi_started = false;
    }
    http_stop();
    return esp_wifi_set_mode(mode);
}

esp_err_t wifi_start_now(void)
{
    ESP_RETURN_ON_ERROR(esp_wifi_start(), TAG, "wifi start");
    esp_wifi_set_ps(WIFI_PS_NONE);
    s_wifi_started = true;
    wifi_update_tx_power();
    return ESP_OK;
}

esp_err_t wifi_start_ap(void)
{
    wifi_config_t wc;
    memset(&wc, 0, sizeof(wc));
    snprintf((char *)wc.ap.ssid, sizeof(wc.ap.ssid), "MINI-radio");
    wc.ap.ssid_len = (uint8_t)strlen((char *)wc.ap.ssid);
    wc.ap.channel = 1;
    snprintf((char *)wc.ap.password, sizeof(wc.ap.password), "%s",
             s_ap_pass);
    wc.ap.max_connection = 3;
    wc.ap.authmode = WIFI_AUTH_WPA2_PSK;

    ESP_RETURN_ON_ERROR(wifi_boot(WIFI_MODE_AP), TAG, "ap mode");
    ESP_RETURN_ON_ERROR(esp_wifi_set_config(WIFI_IF_AP, &wc), TAG, "ap cfg");
    ESP_RETURN_ON_ERROR(wifi_start_now(), TAG, "wifi start");
    s_wifi_mode = 1;
    s_ui.wifi_state = 1;
    s_wifi_err[0] = '\0';
    http_start();
    return ESP_OK;
}

esp_err_t wifi_start_apsta(void)
{
    wifi_config_t ap;
    wifi_config_t sta;
    memset(&ap, 0, sizeof(ap));
    snprintf((char *)ap.ap.ssid, sizeof(ap.ap.ssid), "MINI-radio");
    ap.ap.ssid_len = (uint8_t)strlen((char *)ap.ap.ssid);
    ap.ap.channel = 1;
    snprintf((char *)ap.ap.password, sizeof(ap.ap.password), "%s", s_ap_pass);
    ap.ap.max_connection = 3;
    ap.ap.authmode = WIFI_AUTH_WPA2_PSK;

    memset(&sta, 0, sizeof(sta));
    if (s_wifi_ssid[0]) {
        size_t sl = strnlen(s_wifi_ssid, sizeof(sta.sta.ssid) - 1);
        memcpy(sta.sta.ssid, s_wifi_ssid, sl);
        size_t pl = strnlen(s_wifi_pass, sizeof(sta.sta.password) - 1);
        memcpy(sta.sta.password, s_wifi_pass, pl);
        sta.sta.threshold.authmode = (s_wifi_pass[0] == '\0')
                                     ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA2_PSK;
    }

    ESP_RETURN_ON_ERROR(wifi_boot(WIFI_MODE_APSTA), TAG, "apsta mode");
    ESP_RETURN_ON_ERROR(esp_wifi_set_config(WIFI_IF_AP, &ap), TAG, "ap cfg");
    if (s_wifi_ssid[0]) {
        ESP_RETURN_ON_ERROR(esp_wifi_set_config(WIFI_IF_STA, &sta),
                            TAG, "sta cfg");
    }
    ESP_RETURN_ON_ERROR(wifi_start_now(), TAG, "wifi start");
    if (s_wifi_ssid[0]) {
        ESP_RETURN_ON_ERROR(esp_wifi_connect(), TAG, "wifi connect");
    }
    s_wifi_mode = 3;
    s_ui.wifi_state = 1;
    s_wifi_err[0] = '\0';
    http_start();
    return ESP_OK;
}

esp_err_t wifi_sta_connect(void)
{
    if (s_wifi_ssid[0] == '\0') {
        return ESP_ERR_INVALID_STATE;
    }
    s_wifi_err[0] = '\0';
    wifi_config_t wc;
    memset(&wc, 0, sizeof(wc));
    size_t sl = strnlen(s_wifi_ssid, sizeof(wc.sta.ssid) - 1);
    memcpy(wc.sta.ssid, s_wifi_ssid, sl);
    size_t pl = strnlen(s_wifi_pass, sizeof(wc.sta.password) - 1);
    memcpy(wc.sta.password, s_wifi_pass, pl);
    wc.sta.threshold.authmode = (s_wifi_pass[0] == '\0') ? WIFI_AUTH_OPEN
                                                         : WIFI_AUTH_WPA2_PSK;

    ESP_RETURN_ON_ERROR(wifi_boot(WIFI_MODE_STA), TAG, "sta mode");
    ESP_RETURN_ON_ERROR(esp_wifi_set_config(WIFI_IF_STA, &wc), TAG, "sta cfg");
    ESP_RETURN_ON_ERROR(wifi_start_now(), TAG, "wifi start");
    ESP_RETURN_ON_ERROR(esp_wifi_connect(), TAG, "wifi connect");
    s_wifi_mode = 2;
    s_ui.wifi_state = 2;
    http_start();
    return ESP_OK;
}

esp_err_t wifi_setup_connect(const char *ssid, const char *pass)
{
    if (!ssid || !pass || !s_wifi_started || s_wifi_mode != 3) {
        return ESP_ERR_INVALID_STATE;
    }
    wifi_config_t wc;
    memset(&wc, 0, sizeof(wc));
    size_t sl = strnlen(ssid, sizeof(wc.sta.ssid) - 1);
    memcpy(wc.sta.ssid, ssid, sl);
    size_t pl = strnlen(pass, sizeof(wc.sta.password) - 1);
    memcpy(wc.sta.password, pass, pl);
    wc.sta.threshold.authmode = pass[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    esp_wifi_disconnect();
    ESP_RETURN_ON_ERROR(esp_wifi_set_config(WIFI_IF_STA, &wc),
                        TAG, "setup sta cfg");
    ESP_RETURN_ON_ERROR(esp_wifi_connect(), TAG, "setup connect");
    s_sta_retry = 0;
    s_wifi_err[0] = '\0';
    s_ui.wifi_state = 1;
    wifi_saved_add(ssid, pass);
    return ESP_OK;
}

void wifi_scan_start(void)
{
    if (!s_wifi_started || (s_wifi_mode != 2 && s_wifi_mode != 3)) {
        esp_err_t e = wifi_boot(WIFI_MODE_STA);
        if (e != ESP_OK) {
            ESP_LOGE(TAG, "scan: wifi_boot failed (%s), int=%u blk=%u",
                     esp_err_to_name(e),
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                     (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
            toast("WIFI ERR");
            return;
        }
        e = wifi_start_now();
        if (e != ESP_OK) {
            ESP_LOGE(TAG, "scan: wifi_start failed (%s), int=%u blk=%u",
                     esp_err_to_name(e),
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                     (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
            toast("WIFI ERR");
            return;
        }
        s_wifi_mode = 2;
        s_ui.wifi_state = 2;
    }
    s_scan_done = false;
    s_scan_n = 0;
    s_scan_running = true;
    esp_err_t se = esp_wifi_scan_start(NULL, false);
    if (se != ESP_OK) {
        ESP_LOGE(TAG, "scan: esp_wifi_scan_start failed (%s), mode=%u started=%d",
                 esp_err_to_name(se), (unsigned)s_wifi_mode, (int)s_wifi_started);
        s_scan_running = false;
        toast("SCAN ERR");
    }
}

void wifi_scan_cancel(void)
{
    if (s_scan_running) {
        esp_wifi_scan_stop();
        s_scan_running = false;
    }
    s_scan_done = false;
}

/* ------------------------------------------------------------- Wi-Fi 스캔 */


/* ------------------------------------------------------- 저장된 Wi-Fi 목록 */

/* 저장 목록은 NVS 한 곳에만 둔다(플래시 파일 없음). 단일 SSID/비밀번호는
   설정 저장소(storage)가 따로 보관한다. */
#define WIFI_SAVED_MAX 8
#define WIFI_NVS_NS    "wifi"
#define WIFI_NVS_KEY   "saved"

typedef struct {
    char ssid[33];
    char pass[65];
} wifi_saved_t;

static wifi_saved_t s_saved[WIFI_SAVED_MAX];
static int  s_saved_n;
static bool s_saved_loaded;

static void saved_load(void)
{
    if (s_saved_loaded) {
        return;
    }
    s_saved_loaded = true;
    s_saved_n = 0;
    memset(s_saved, 0, sizeof(s_saved));
    nvs_handle_t h;
    if (nvs_open(WIFI_NVS_NS, NVS_READONLY, &h) != ESP_OK) {
        return;
    }
    size_t sz = 0;
    if (nvs_get_blob(h, WIFI_NVS_KEY, NULL, &sz) == ESP_OK &&
        sz >= sizeof(wifi_saved_t) && sz <= sizeof(s_saved)) {
        if (nvs_get_blob(h, WIFI_NVS_KEY, s_saved, &sz) == ESP_OK) {
            s_saved_n = (int)(sz / sizeof(wifi_saved_t));
            if (s_saved_n > WIFI_SAVED_MAX) {
                s_saved_n = WIFI_SAVED_MAX;
            }
        }
    }
    nvs_close(h);
    /* 옛 항목이나 빈 칸은 버린다. */
    int n = 0;
    for (int i = 0; i < s_saved_n; ++i) {
        s_saved[i].ssid[sizeof(s_saved[0].ssid) - 1] = '\0';
        s_saved[i].pass[sizeof(s_saved[0].pass) - 1] = '\0';
        if (s_saved[i].ssid[0]) {
            if (n != i) {
                s_saved[n] = s_saved[i];
            }
            ++n;
        }
    }
    s_saved_n = n;
    for (int i = s_saved_n; i < WIFI_SAVED_MAX; ++i) {
        memset(&s_saved[i], 0, sizeof(s_saved[i]));
    }
}

static void saved_store(void)
{
    nvs_handle_t h;
    if (nvs_open(WIFI_NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    size_t sz = sizeof(wifi_saved_t) * (size_t)s_saved_n;
    if (sz == 0) {
        nvs_erase_key(h, WIFI_NVS_KEY);
    } else {
        nvs_set_blob(h, WIFI_NVS_KEY, s_saved, sz);
    }
    nvs_commit(h);
    nvs_close(h);
}

int wifi_saved_count(void)
{
    saved_load();
    return s_saved_n;
}

const char *wifi_saved_ssid(int idx)
{
    saved_load();
    if (idx < 0 || idx >= s_saved_n) {
        return "";
    }
    return s_saved[idx].ssid;
}

const char *wifi_saved_pass(int idx)
{
    saved_load();
    if (idx < 0 || idx >= s_saved_n) {
        return "";
    }
    return s_saved[idx].pass;
}

void wifi_saved_add(const char *ssid, const char *pass)
{
    if (!ssid || !ssid[0]) {
        return;
    }
    saved_load();
    int found = -1;
    for (int i = 0; i < s_saved_n; ++i) {
        if (strcmp(s_saved[i].ssid, ssid) == 0) {
            found = i;
            break;
        }
    }
    if (found < 0) {
        if (s_saved_n >= WIFI_SAVED_MAX) {
            return;
        }
        found = s_saved_n++;
    }
    /* 같은 SSID/비밀번호면 다시 쓰지 않는다 (재접속마다 플래시 쓰기 방지) */
    bool changed = (strcmp(s_saved[found].ssid, ssid) != 0 ||
                    strcmp(s_saved[found].pass, pass ? pass : "") != 0);
    snprintf(s_saved[found].ssid, sizeof(s_saved[0].ssid), "%s", ssid);
    snprintf(s_saved[found].pass, sizeof(s_saved[0].pass), "%s", pass ? pass : "");
    if (changed) {
        saved_store();
    }
}

bool wifi_saved_remove(int idx)
{
    saved_load();
    if (idx < 0 || idx >= s_saved_n) {
        return false;
    }
    for (int i = idx; i < s_saved_n - 1; ++i) {
        s_saved[i] = s_saved[i + 1];
    }
    --s_saved_n;
    saved_store();
    return true;
}

bool wifi_saved_has(const char *ssid)
{
    saved_load();
    for (int i = 0; i < s_saved_n; ++i) {
        if (strcmp(s_saved[i].ssid, ssid) == 0) {
            return true;
        }
    }
    return false;
}

/* 스캔 결과에 저장된 SSID 가 있으면 그 중 가장 센 쪽으로 연결한다. */
void wifi_saved_auto_connect(void)
{
    saved_load();
    if (s_saved_n == 0 || s_sta_connected) {
        return;
    }
    if (s_wifi_mode != 2 && s_wifi_mode != 3) {
        return;
    }
    int best = -1;
    int best_rssi = -128;
    for (int i = 0; i < s_saved_n; ++i) {
        for (uint16_t k = 0; k < s_scan_n && k < 16; ++k) {
            if (strcmp((char *)s_scan_recs[k].ssid, s_saved[i].ssid) == 0 &&
                s_scan_recs[k].rssi > best_rssi) {
                best = i;
                best_rssi = s_scan_recs[k].rssi;
            }
        }
    }
    if (best < 0) {
        return;
    }
    ESP_LOGI(TAG, "auto connect to saved '%s' (%d dBm)", s_saved[best].ssid,
             best_rssi);
    snprintf(s_wifi_ssid, sizeof(s_wifi_ssid), "%s", s_saved[best].ssid);
    snprintf(s_wifi_pass, sizeof(s_wifi_pass), "%s", s_saved[best].pass);
    esp_wifi_disconnect();
    wifi_config_t wc;
    memset(&wc, 0, sizeof(wc));
    size_t sl = strnlen(s_wifi_ssid, sizeof(wc.sta.ssid) - 1);
    memcpy(wc.sta.ssid, s_wifi_ssid, sl);
    size_t pl = strnlen(s_wifi_pass, sizeof(wc.sta.password) - 1);
    memcpy(wc.sta.password, s_wifi_pass, pl);
    wc.sta.threshold.authmode = s_wifi_pass[0] ? WIFI_AUTH_WPA2_PSK
                                               : WIFI_AUTH_OPEN;
    if (esp_wifi_set_config(WIFI_IF_STA, &wc) == ESP_OK) {
        s_sta_retry = 0;
        s_wifi_err[0] = '\0';
        esp_wifi_connect();
    }
}
