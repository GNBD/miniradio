/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

void addons_open(void);
void addons_redraw(void);
void addons_move(int d);
void addons_press(void);

/* Add-on Settings: Unknown sources and Root. */
void addons_settings_open(void);
void addons_settings_draw(void);
void addons_settings_move(int d);
void addons_settings_press(void);

#ifdef __cplusplus
}
#endif
