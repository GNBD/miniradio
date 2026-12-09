/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * Weather app interfaces.
 */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

void weather_open(void);
void weather_poll(void);
void weather_page_move(int d);
void weather_refresh(void);
void weather_redraw(void);
void weather_location_changed(void);
void weather_set_mode(int mode);

/* Setting coordinates (the place the weather app uses). */
float weather_lat(void);
float weather_lon(void);

#ifdef __cplusplus
}
#endif
