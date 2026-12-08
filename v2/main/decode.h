/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void decode_start(void);
void decode_stop(void);
bool decode_poll(uint32_t now);
void decode_cycle_mode(void);
void decode_cycle_gpio(int dir);
void decode_set_gpio(int pin);
void decode_set_mode(int idx);

bool        decode_running(void);
const char *decode_mode_str(void);
int         decode_gpio(void);
int         decode_level(void);
const char *decode_text(void);

/* SSTV 모드에서 쌓인 수신 엔벨로프 (SSTV_W x SSTV_H, 8비트 밝기).
   실제 ADC 샘플에서 만든 값이며, filled 는 지금까지 채워진 열 수다. */
const uint8_t *decode_image(int *w, int *h, int *filled);

#ifdef __cplusplus
}
#endif
