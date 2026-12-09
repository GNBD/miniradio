/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * Wi-Fi app / saved-network screen entry points.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void open_wifi_app(void);
void wifi_app_draw(void);
void wifi_app_move(int d);
void wifi_app_action(void);
void wifi_app_long(void);
void wifi_app_tick(uint32_t now);
void wifi_scan_settled(void);

void wifi_saved_open(void);
void wifi_saved_draw(void);
void wifi_saved_move(int d);
void wifi_saved_press(void);
void wifi_saved_delete(void);

void start_scan_page(void);
void build_scan_arrays(void);
void scan_list_draw(void);
void open_scan_list(void);
void scan_list_move(int d);

#ifdef __cplusplus
}
#endif
