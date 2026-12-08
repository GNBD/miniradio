/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 *
 * Wi-Fi station 관리. esp_wifi + esp_netif + NVS("settings" 파티션).
 *   - 메뉴에서 켜고 끄기
 *   - 주변 AP 스캔(비동기, UI를 막지 않음)
 *   - SSID/비밀번호 저장, 부팅 시 자동 재연결
 */
#pragma once

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum
{
  MR_WIFI_OFF = 0,
  MR_WIFI_IDLE,
  MR_WIFI_CONNECTING,
  MR_WIFI_CONNECTED,
  MR_WIFI_FAILED
} mr_wifi_state_t;

typedef struct
{
  char   ssid[33];
  int8_t rssi;
  uint8_t auth;      /* 0 = open */
} mr_wifi_ap_t;

bool mr_wifi_init(void);
void mr_wifi_poll(void);

bool mr_wifi_enabled(void);
void mr_wifi_set_enabled(bool on);

mr_wifi_state_t mr_wifi_state(void);
const char *mr_wifi_state_str(void);
bool mr_wifi_connected(void);
const char *mr_wifi_ip(void);
int  mr_wifi_rssi(void);

const char *mr_wifi_saved_ssid(void);
bool mr_wifi_has_saved(void);
void mr_wifi_forget(void);

/* 저장 + 연결. 성공/실패는 mr_wifi_state()로 확인한다. */
bool mr_wifi_connect(const char *ssid, const char *pass);

/* 스캔: 시작하면 별도 태스크가 돌고, 끝나면 scan_done()이 true가 된다. */
void mr_wifi_scan_start(void);
bool mr_wifi_scanning(void);
bool mr_wifi_scan_done(void);
int  mr_wifi_scan_count(void);
const mr_wifi_ap_t *mr_wifi_scan_at(int idx);

#ifdef __cplusplus
}
#endif
