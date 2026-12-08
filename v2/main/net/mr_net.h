/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 *
 * Lua용 네트워킹 (일반 권한). esp_http_client로 짧은 HTTP/HTTPS GET을 한다.
 * 응답은 max 바이트까지만 담고, 그 뒤는 버린다(메모리 보호).
 */
#pragma once

#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MR_HTTP_MAX_BODY (32 * 1024)
#define MR_HTTP_DEFAULT_TIMEOUT_MS 8000

/* 반환 0 = 성공(status/body 채움), -1 = 실패 */
int mr_http_get(const char *url, char *body, size_t max,
                int *status_out, int timeout_ms);

#ifdef __cplusplus
}
#endif
