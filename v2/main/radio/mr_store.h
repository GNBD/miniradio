/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 *
 * 설정·프리셋 저장. 실제 저장소는 보드의 ats_mini_nv_* (플래시 MTD config)이고,
 * 여기서는 버전·CRC가 붙은 한 덩어리 블롭으로 다룬다. 손상된 블롭은 버린다.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

bool mr_store_load(void);     /* 저장값이 없거나 깨졌으면 false */
bool mr_store_save(void);
void mr_store_mark_dirty(void);
bool mr_store_flush_due(uint32_t now_ms);   /* 2초 디바운스 */

#ifdef __cplusplus
}
#endif
