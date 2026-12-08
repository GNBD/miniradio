/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 *
 * I2C0 공유 버스. SI4732 드라이버와 Lua Root API가 같은 버스를 쓴다.
 */
#pragma once

#include <stdint.h>
#include <stddef.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t i2c_bus_init(void);

/* addr 장치에 쓰고(있으면) 이어서 읽는다. 반환 0 = 성공. */
int i2c_bus_xfer(uint8_t addr, const void *wr, size_t wrlen,
                 void *rd, size_t rdlen);

#ifdef __cplusplus
}
#endif
