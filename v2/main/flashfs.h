/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * /flash filesystem helpers (see flashfs.c).
 */
#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define FLASHFS_MAX_ENTRIES 64
#define FLASHFS_PATH_MAX    160

typedef struct {
    char     name[48];
    uint32_t size;
    bool     dir;
} flashfs_entry_t;

esp_err_t flashfs_mount(void);
bool      flashfs_ready(void);
void      flashfs_info(size_t *total, size_t *used);

bool flashfs_path(const char *in, char *out, size_t n);
int  flashfs_size(const char *path);
bool flashfs_read_file(const char *path, char *buf, size_t cap, size_t *len);
bool flashfs_write_file(const char *path, const char *data, size_t len,
                        bool append);
bool flashfs_remove(const char *path);
bool flashfs_mkdir(const char *path);
bool flashfs_rename(const char *from, const char *to);
uint32_t flashfs_crc(const void *data, size_t len);
int  flashfs_list(const char *dir, flashfs_entry_t *out, int max);

#ifdef __cplusplus
}
#endif
