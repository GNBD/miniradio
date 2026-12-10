/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * Wi-Fi lifecycle and the saved-network list (NVS namespace "wifi").
 */
#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

int         wifi_saved_count(void);
const char *wifi_saved_ssid(int idx);
const char *wifi_saved_pass(int idx);
void        wifi_saved_add(const char *ssid, const char *pass);
bool        wifi_saved_remove(int idx);
bool        wifi_saved_has(const char *ssid);
void        wifi_saved_auto_connect(void);

/* Deferred work from the Wi-Fi event task (saving the network, SNTP). */
void        wifi_pending_work(void);

#ifdef __cplusplus
}
#endif
