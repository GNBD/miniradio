/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 *
 * /flash 파일시스템. ESP32-S3 플래시의 1 MiB 파티션을 SMARTFS로 마운트하고,
 * 첫 부팅에 /flash/addons 를 만들어 바로 실행해 볼 수 있는 예제 애드온을 넣는다.
 * 설정 저장 영역(0xC00000, 8 KiB)과는 겹치지 않는 0x800000 을 쓴다.
 */
#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifdef MR_SIM
#  define MR_FS_BASE   "flash"
#else
#  define MR_FS_BASE   "/flash"
#endif

#define MR_FS_ADDONS   MR_FS_BASE "/addons"
#define MR_FS_PATH_MAX 96

/* 부팅 시 1회: 마운트하고 addons 디렉터리·샘플을 준비한다.
 * 실패해도 라디오 자체는 그대로 동작한다(애드온·파일 관리자만 꺼짐). */

bool mr_fs_mount(void);
bool mr_fs_ready(void);
const char *mr_fs_root(void);

/* 경로 해석: 상대 경로는 /flash 기준. ".."로 /flash 밖을 나가면 NULL. */
const char *mr_fs_resolve(const char *path, char *out, size_t len);

/* 디렉터리 나열 */
typedef void (*mr_fs_list_cb)(void *arg, const char *name, uint32_t size,
                              bool is_dir);

int  mr_fs_list(const char *path, mr_fs_list_cb cb, void *arg, int max);

/* 파일 */
long mr_fs_size(const char *path);
bool mr_fs_exists(const char *path);
bool mr_fs_is_dir(const char *path);
int  mr_fs_read(const char *path, char *buf, size_t max);
int  mr_fs_write(const char *path, const void *data, size_t len);
int  mr_fs_append(const char *path, const void *data, size_t len);
int  mr_fs_remove(const char *path);
int  mr_fs_mkdir(const char *path);
uint32_t mr_fs_crc(const char *path);      /* 0 = 읽기 실패 */

/* 이 파일이 펌웨어가 심은 첫-party 애드온인가 (.trust 목록과 내용 CRC 비교) */
bool mr_fs_is_trusted(const char *name);

/* 서비스 켜짐 상태 저장/조회 (/flash/addons/.enabled) */
bool mr_fs_service_enabled(const char *name);
void mr_fs_set_service_enabled(const char *name, bool on);

/* 시리얼 콘솔로 파일 넣기(mrput) 수신 스레드 (mr_put.c) */
void mr_put_start(void);

#ifdef __cplusplus
}
#endif
