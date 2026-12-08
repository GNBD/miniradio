/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 *
 * 시뮬레이터용 Wi-Fi / HTTP 가짜 구현. 화면과 Lua API 회귀 확인용.
 */
#include <string.h>
#include <stdio.h>

#include "mr_wifi.h"
#include "mr_net.h"

static bool s_enabled = true;
static mr_wifi_state_t s_state = MR_WIFI_CONNECTED;
static char s_ip[16] = "192.168.0.42";
static int s_rssi = -48;
static char s_saved[33] = "GNBD-Lab";

static const mr_wifi_ap_t s_aps[] =
{
  { "GNBD-Lab",      -48, 1 },
  { "iptime-2F",     -62, 1 },
  { "KT_GiGA_5G",    -70, 1 },
  { "Pohang_Free",   -77, 0 },
  { "Cafe_WiFi",     -84, 1 },
};

bool mr_wifi_init(void) { return true; }
void mr_wifi_poll(void) { }
bool mr_wifi_enabled(void) { return s_enabled; }
void mr_wifi_set_enabled(bool on) { s_enabled = on; s_state = on ? MR_WIFI_CONNECTED : MR_WIFI_OFF; }
mr_wifi_state_t mr_wifi_state(void) { return s_state; }
bool mr_wifi_connected(void) { return s_state == MR_WIFI_CONNECTED; }
const char *mr_wifi_ip(void) { return s_ip; }
int mr_wifi_rssi(void) { return s_rssi; }
const char *mr_wifi_saved_ssid(void) { return s_saved; }
bool mr_wifi_has_saved(void) { return s_saved[0] != 0; }
void mr_wifi_forget(void) { s_saved[0] = 0; }
bool mr_wifi_connect(const char *ssid, const char *pass)
{
  (void)pass;
  snprintf(s_saved, sizeof(s_saved), "%s", ssid);
  s_state = MR_WIFI_CONNECTED;
  return true;
}

void mr_wifi_scan_start(void) { }
bool mr_wifi_scanning(void) { return false; }
bool mr_wifi_scan_done(void) { return true; }

int mr_wifi_scan_count(void)
{
  return (int)(sizeof(s_aps) / sizeof(s_aps[0]));
}

const mr_wifi_ap_t *mr_wifi_scan_at(int idx)
{
  if (idx < 0 || idx >= mr_wifi_scan_count())
    {
      return NULL;
    }

  return &s_aps[idx];
}

const char *mr_wifi_state_str(void)
{
  switch (s_state)
    {
      case MR_WIFI_OFF:        return "Off";
      case MR_WIFI_IDLE:       return "Idle";
      case MR_WIFI_CONNECTING: return "Connecting";
      case MR_WIFI_CONNECTED:  return "Connected";
      default:                 return "Failed";
    }
}

int mr_http_get(const char *url, char *body, size_t max,
                int *status_out, int timeout_ms)
{
  (void)timeout_ms;

  if (url == NULL || strncmp(url, "http", 4) != 0)
    {
      return -1;
    }

  snprintf(body, max, "sim-ok %s", url);

  if (status_out != NULL)
    {
      *status_out = 200;
    }

  return 0;
}
