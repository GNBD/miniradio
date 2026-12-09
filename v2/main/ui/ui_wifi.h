/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * Wi-Fi page drawing (mode segments + network list).
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void ui_draw_wifi_page(int cursor, uint8_t mode, const char *ssid,
                       const char *ip, const char *err,
                       const char *const *names, const bool *secure,
                       const int *rssi, int count, int top, int sel,
                       const char *const *extra, const bool *extra_secure,
                       int extra_n, bool scanning);

#ifdef __cplusplus
}
#endif
