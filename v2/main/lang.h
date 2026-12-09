/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * Language packs and the string lookup used by every screen.
 */
#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

void        lang_init(void);
int         lang_count(void);
const char *lang_code_at(int i);
const char *lang_name_at(int i);
const char *lang_flag_at(int i);
const char *lang_code(void);
bool        lang_set(const char *code);
void        lang_rescan(void);

/* 영어 원문을 키로 현재 언어의 문자열을 돌려준다 (없으면 원문). */
const char *tr(const char *en);
const char *lang_str(const char *key, const char *fallback);

/* /flash/lang 폴더와 편집 가능한 ko.lua 예제를 만든다. */
void lang_install_examples(void);

#ifdef __cplusplus
}
#endif
