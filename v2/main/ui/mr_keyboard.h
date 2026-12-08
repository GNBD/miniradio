/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 *
 * 320x170 공용 온스크린 QWERTY 키보드.
 * 엔코더만으로 조작한다: 돌리기 = 선택 이동, 짧게 = 키 입력, 길게 = 지우기.
 * Wi-Fi 비밀번호, 파일 이름, Lua mr.input_text()가 같은 키보드를 쓴다.
 */
#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum
{
  MR_KB_TEXT = 0,
  MR_KB_PASSWORD,
  MR_KB_NUMBER
} mr_kb_mode_t;

typedef void (*mr_kb_done_cb)(bool ok, const char *text, void *arg);

#define MR_KB_TEXT_MAX 63

void mr_keyboard_open(const char *title, const char *initial,
                      mr_kb_mode_t mode, mr_kb_done_cb cb, void *arg);
void mr_keyboard_close(bool ok);
bool mr_keyboard_active(void);
const char *mr_keyboard_text(void);

/* action: 0 = 회전, 1 = 짧게, 2 = 길게 */
void mr_keyboard_input(int delta, int action);
void mr_keyboard_draw(void);

/* ---- Lua mr.input_text()용 블로킹 요청 ---- */

bool mr_keyboard_prompt_pending(void);
bool mr_keyboard_prompt_pending_open(void);   /* UI 스레드가 호출 */
bool mr_keyboard_prompt_blocking(const char *title, const char *initial,
                                 bool password, char *out, size_t len,
                                 uint32_t timeout_ms);

#ifdef __cplusplus
}
#endif
