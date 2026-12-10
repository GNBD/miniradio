/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * 실행형(add-on app) Lua 애드온.
 *
 *   -- @name <label>
 *   -- @wifi            네트워크가 필요하면 선언 (독점 모드에서 Wi-Fi 허용)
 *
 * 설치 과정은 없다. /flash 어디에 있든 .lua 파일을 Files 화면에서 고르면
 * 그 자리에서 실행되고, 끝나면(또는 길게 눌러 나가면) 메인 라디오로 돌아온다.
 *
 * 평소 메모리 사용은 0 이다. Lua VM, 스크립트 버퍼는 실행할 때만 PSRAM 에서
 * 할당하고, 애드온 태스크 스택은 내부 RAM 에서 잡는다(PSRAM 스택은 플래시를
 * 읽는 호출과 함께 쓸 수 없다). 종료 시 전부 해제한다.
 *
 * Unknown sources OF F 는 펌웨어에 들어 있는 예제만 실행한다
 * ( /flash/addons/.trust 의 CRC 목록으로 판별 ).
 */
#pragma once

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 스크립트는 PSRAM 에 올리므로 크게 잡아도 내부 RAM 을 쓰지 않는다. */
#define ADDON_SCRIPT_MAX (64 * 1024)

/* input codes shared with the Lua poll_input() */
enum {
    ADDON_IN_LEFT = -1,
    ADDON_IN_RIGHT = 1,
    ADDON_IN_CLICK = 2,
    ADDON_IN_LONG = 3,
};

void addons_init(void);

bool addons_unknown_sources(void);
void addons_set_unknown_sources(bool on);
bool addons_root(void);
void addons_set_root(bool on);

/* 헤더만 읽어 네트워크 필요 여부(-- @wifi)를 돌려준다. */
bool addons_wants_wifi(const char *path);
/* 펌웨어 예제(.trust CRC 목록)인지 검사. */
bool addons_is_trusted(const char *path);

/* Files 화면에서 .lua 를 실행. 실패하면 addons_last_error() 참고. */
bool addons_run_path(const char *path);
bool addons_app_active(void);
bool addons_capture_input(void);
void addons_input(int code);
bool addons_take_input(int *code);
bool addons_wait_input(int *code, uint32_t timeout_ms);
void addons_request_exit(void);
bool addons_exit_requested(void);
bool addons_take_done(void);

/* 독점 모드: 애드온이 도는 동안 다른 기능/백그라운드 작업을 멈춘다. */
void addons_restore_system(void);
void addons_loading_screen(const char *msg);
void addons_stop_all(void);
const char *addons_last_error(void);

/* mr.toast: 화면 아래 알약 (애드온 앱 전용) */
void addons_toast(const char *msg);

#ifdef __cplusplus
}
#endif
