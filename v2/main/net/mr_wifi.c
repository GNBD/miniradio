/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 */
#include <string.h>
#include <stdio.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_wifi.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "mr_wifi.h"

static const char *TAG = "wifi";

#define WIFI_NS       "wifi"
#define KEY_SSID      "ssid"
#define KEY_PASS      "pass"
#define KEY_ENABLED   "en"

#define SCAN_MAX 24

static bool s_inited;
static bool s_started;
static volatile bool s_enabled;
static volatile mr_wifi_state_t s_state = MR_WIFI_OFF;
static char s_ip[16];
static int  s_rssi;

static char s_saved_ssid[33];
static char s_saved_pass[65];

static mr_wifi_ap_t s_aps[SCAN_MAX];
static int s_ap_count;
static volatile bool s_scanning;
static volatile bool s_scan_done;
static SemaphoreHandle_t s_ap_lock;

static esp_netif_t *s_netif;
static bool s_handlers;

/* ---- NVS ---- */

static void load_saved(void)
{
    nvs_handle_t h;

    s_saved_ssid[0] = 0;
    s_saved_pass[0] = 0;
    s_enabled = false;

    if (nvs_open(WIFI_NS, NVS_READONLY, &h) != ESP_OK) {
        return;
    }

    size_t n = sizeof(s_saved_ssid);
    nvs_get_str(h, KEY_SSID, s_saved_ssid, &n);

    n = sizeof(s_saved_pass);
    nvs_get_str(h, KEY_PASS, s_saved_pass, &n);

    uint8_t en = 0;
    if (nvs_get_u8(h, KEY_ENABLED, &en) == ESP_OK) {
        s_enabled = en != 0;
    } else {
        s_enabled = s_saved_ssid[0] != 0;
    }

    nvs_close(h);
}

static void save_saved(void)
{
    nvs_handle_t h;

    if (nvs_open(WIFI_NS, NVS_READWRITE, &h) != ESP_OK) {
        return;
    }

    nvs_set_str(h, KEY_SSID, s_saved_ssid);
    nvs_set_str(h, KEY_PASS, s_saved_pass);
    nvs_set_u8(h, KEY_ENABLED, s_enabled ? 1 : 0);
    nvs_commit(h);
    nvs_close(h);
}

/* ---- 상태 ---- */

static void set_state(mr_wifi_state_t st)
{
    s_state = st;
    ESP_LOGI(TAG, "state %d (%s)", (int)st, mr_wifi_state_str());
}

bool mr_wifi_enabled(void) { return s_enabled; }
mr_wifi_state_t mr_wifi_state(void) { return s_state; }
bool mr_wifi_connected(void) { return s_state == MR_WIFI_CONNECTED; }
const char *mr_wifi_ip(void) { return s_ip; }
int mr_wifi_rssi(void) { return s_rssi; }
const char *mr_wifi_saved_ssid(void) { return s_saved_ssid; }
bool mr_wifi_has_saved(void) { return s_saved_ssid[0] != 0; }

const char *mr_wifi_state_str(void)
{
    switch (s_state) {
    case MR_WIFI_OFF:        return "Off";
    case MR_WIFI_IDLE:       return "Idle";
    case MR_WIFI_CONNECTING: return "Connecting";
    case MR_WIFI_CONNECTED:  return "Connected";
    default:                 return "Failed";
    }
}

/* ---- 이벤트 ---- */

static void on_wifi_event(void *arg, esp_event_base_t base,
                          int32_t id, void *data)
{
    (void)arg;
    (void)base;

    if (id == WIFI_EVENT_STA_START) {
        if (s_enabled && s_saved_ssid[0] != 0) {
            esp_wifi_connect();
            set_state(MR_WIFI_CONNECTING);
        } else {
            set_state(MR_WIFI_IDLE);
        }
    } else if (id == WIFI_EVENT_STA_DISCONNECTED) {
        s_ip[0] = 0;
        s_rssi = 0;

        if (!s_enabled) {
            set_state(MR_WIFI_OFF);
        } else if (s_state == MR_WIFI_CONNECTED) {
            /* 끊기면 한 번 다시 시도한다 */
            set_state(MR_WIFI_CONNECTING);
            esp_wifi_connect();
        } else {
            set_state(MR_WIFI_FAILED);
        }
    }
}

static void on_ip_event(void *arg, esp_event_base_t base,
                        int32_t id, void *data)
{
    (void)arg;
    (void)base;

    if (id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *ev = (ip_event_got_ip_t *)data;
        snprintf(s_ip, sizeof(s_ip), IPSTR, IP2STR(&ev->ip_info.ip));
        set_state(MR_WIFI_CONNECTED);
    }
}

/* ---- 시작/정지 ---- */

static bool wifi_start(void)
{
    if (s_started) {
        return true;
    }

    if (esp_wifi_start() != ESP_OK) {
        return false;
    }

    s_started = true;
    return true;
}

bool mr_wifi_init(void)
{
    if (s_inited) {
        return true;
    }

    s_ap_lock = xSemaphoreCreateMutex();

    load_saved();

    if (esp_netif_init() != ESP_OK) {
        ESP_LOGE(TAG, "netif init failed");
        return false;
    }

    esp_err_t err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "event loop: %s", esp_err_to_name(err));
        return false;
    }

    s_netif = esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    if (esp_wifi_init(&cfg) != ESP_OK) {
        ESP_LOGE(TAG, "wifi init failed");
        return false;
    }

    esp_wifi_set_storage(WIFI_STORAGE_RAM);
    esp_wifi_set_mode(WIFI_MODE_STA);

    if (!s_handlers) {
        esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                            on_wifi_event, NULL, NULL);
        esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                            on_ip_event, NULL, NULL);
        s_handlers = true;
    }

    s_inited = true;
    s_state = MR_WIFI_OFF;

    if (s_enabled) {
        wifi_start();
        if (s_saved_ssid[0] == 0) {
            set_state(MR_WIFI_IDLE);
        } else {
            wifi_config_t wc = { 0 };
            snprintf((char *)wc.sta.ssid, sizeof(wc.sta.ssid), "%.31s", s_saved_ssid);
            snprintf((char *)wc.sta.password, sizeof(wc.sta.password), "%.63s", s_saved_pass);
            esp_wifi_set_config(WIFI_IF_STA, &wc);
            esp_wifi_connect();
            set_state(MR_WIFI_CONNECTING);
        }
    }

    ESP_LOGI(TAG, "init done (saved=%s, enabled=%d)", s_saved_ssid, s_enabled);
    return true;
}

void mr_wifi_set_enabled(bool on)
{
    if (!s_inited) {
        return;
    }

    s_enabled = on;
    save_saved();

    if (!on) {
        esp_wifi_disconnect();
        if (s_started) {
            esp_wifi_stop();
            s_started = false;
        }
        s_ip[0] = 0;
        s_rssi = 0;
        set_state(MR_WIFI_OFF);
        return;
    }

    if (!wifi_start()) {
        set_state(MR_WIFI_FAILED);
        return;
    }

    if (s_saved_ssid[0] != 0) {
        esp_wifi_connect();
        set_state(MR_WIFI_CONNECTING);
    } else {
        set_state(MR_WIFI_IDLE);
    }
}

bool mr_wifi_connect(const char *ssid, const char *pass)
{
    if (!s_inited && !mr_wifi_init()) {
        return false;
    }

    if (ssid == NULL || ssid[0] == 0) {
        return false;
    }

    snprintf(s_saved_ssid, sizeof(s_saved_ssid), "%s", ssid);
    snprintf(s_saved_pass, sizeof(s_saved_pass), "%s", pass ? pass : "");
    s_enabled = true;
    save_saved();

    if (!wifi_start()) {
        set_state(MR_WIFI_FAILED);
        return false;
    }

    wifi_config_t wc = { 0 };
    snprintf((char *)wc.sta.ssid, sizeof(wc.sta.ssid), "%.31s", s_saved_ssid);
    snprintf((char *)wc.sta.password, sizeof(wc.sta.password), "%.63s", s_saved_pass);

    if (esp_wifi_set_config(WIFI_IF_STA, &wc) != ESP_OK) {
        return false;
    }

    esp_wifi_disconnect();
    esp_wifi_connect();
    set_state(MR_WIFI_CONNECTING);
    return true;
}

void mr_wifi_forget(void)
{
    s_saved_ssid[0] = 0;
    s_saved_pass[0] = 0;
    save_saved();

    if (s_inited) {
        esp_wifi_disconnect();
    }
}

/* ---- 스캔 ---- */

static void scan_task(void *arg)
{
    (void)arg;

    uint16_t n = SCAN_MAX;
    static wifi_ap_record_t recs[SCAN_MAX];

    if (esp_wifi_scan_start(NULL, true) != ESP_OK) {
        s_scanning = false;
        s_scan_done = true;
        vTaskDelete(NULL);
        return;
    }

    if (esp_wifi_scan_get_ap_records(&n, recs) != ESP_OK) {
        n = 0;
    }

    if (s_ap_lock) {
        xSemaphoreTake(s_ap_lock, portMAX_DELAY);
    }

    s_ap_count = 0;
    for (int i = 0; i < n && s_ap_count < SCAN_MAX; i++) {
        if (recs[i].ssid[0] == 0) {
            continue;
        }
        /* 같은 SSID는 가장 센 것만 */
        int dup = -1;
        for (int j = 0; j < s_ap_count; j++) {
            if (strcmp(s_aps[j].ssid, (const char *)recs[i].ssid) == 0) {
                dup = j;
                break;
            }
        }
        if (dup >= 0) {
            if (recs[i].rssi > s_aps[dup].rssi) {
                s_aps[dup].rssi = recs[i].rssi;
                s_aps[dup].auth = recs[i].authmode != WIFI_AUTH_OPEN;
            }
            continue;
        }
        snprintf(s_aps[s_ap_count].ssid, sizeof(s_aps[0].ssid), "%s",
                 (const char *)recs[i].ssid);
        s_aps[s_ap_count].rssi = recs[i].rssi;
        s_aps[s_ap_count].auth = recs[i].authmode != WIFI_AUTH_OPEN;
        s_ap_count++;
    }

    /* 세기 순 정렬 */
    for (int i = 1; i < s_ap_count; i++) {
        mr_wifi_ap_t key = s_aps[i];
        int j = i - 1;
        while (j >= 0 && s_aps[j].rssi < key.rssi) {
            s_aps[j + 1] = s_aps[j];
            j--;
        }
        s_aps[j + 1] = key;
    }

    if (s_ap_lock) {
        xSemaphoreGive(s_ap_lock);
    }

    s_scanning = false;
    s_scan_done = true;
    vTaskDelete(NULL);
}

void mr_wifi_scan_start(void)
{
    if (!s_inited) {
        if (!mr_wifi_init()) {
            return;
        }
    }

    if (!s_started && !wifi_start()) {
        return;
    }

    if (s_scanning) {
        return;
    }

    s_scanning = true;
    s_scan_done = false;

    if (xTaskCreate(scan_task, "wifi_scan", 4096, NULL, 4, NULL) != pdPASS) {
        s_scanning = false;
        s_scan_done = true;
    }
}

bool mr_wifi_scanning(void) { return s_scanning; }
bool mr_wifi_scan_done(void) { return s_scan_done; }

int mr_wifi_scan_count(void)
{
    int n;

    if (s_ap_lock) {
        xSemaphoreTake(s_ap_lock, portMAX_DELAY);
    }

    n = s_ap_count;

    if (s_ap_lock) {
        xSemaphoreGive(s_ap_lock);
    }

    return n;
}

const mr_wifi_ap_t *mr_wifi_scan_at(int idx)
{
    if (idx < 0) {
        return NULL;
    }

    /* 반환 포인터는 스캔 태스크가 갱신할 수 있다(짧은 읽기용). */
    if (idx >= s_ap_count) {
        return NULL;
    }

    return &s_aps[idx];
}

/* ---- 주기 갱신 ---- */

void mr_wifi_poll(void)
{
    if (s_state == MR_WIFI_CONNECTED) {
        wifi_ap_record_t ap;

        if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
            s_rssi = ap.rssi;
        }
    }
}
