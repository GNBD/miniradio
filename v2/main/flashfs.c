/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * /flash — the LittleFS partition shared by the file manager, the add-on
 * engine, the language packs, the EiBi database and the custom-UI files.
 *
 * The partition table keeps app0/app1 (OTA) untouched and stores this
 * filesystem in the `littlefs` data partition (5.6 MB), mounted at /flash.
 * A failed mount is formatted once, so a blank chip still boots.
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <dirent.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include <errno.h>

#include "esp_log.h"
#include "esp_littlefs.h"
#include "app.h"
#include "flashfs.h"

static const char *TAG = "flash";

#define FLASH_ROOT "/flash"

/*
 * opendir() in the vendored littlefs keeps the directory path with strdup().
 * On this chip strdup() resolves to the ROM table entry, which some builds
 * (and the emulator) do not provide, so compile the standard two-line version
 * here and keep it from being dropped by --gc-sections.
 */
__attribute__((used)) char *strdup(const char *s)
{
    size_t n = strlen(s) + 1;
    char *p = (char *)malloc(n);
    if (p) {
        memcpy(p, s, n);
    }
    return p;
}

esp_err_t flashfs_mount(void)
{
    if (s_fs_mounted) {
        return ESP_OK;
    }
    esp_vfs_littlefs_conf_t cfg = {
        .base_path = FLASH_ROOT,
        .partition_label = "littlefs",
        .format_if_mount_failed = true,
        .dont_mount = false,
    };
    esp_err_t err = esp_vfs_littlefs_register(&cfg);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "mount failed: %s", esp_err_to_name(err));
        return err;
    }
    s_fs_mounted = true;
    size_t tot = 0, used = 0;
    if (esp_littlefs_info("littlefs", &tot, &used) == ESP_OK) {
        ESP_LOGI(TAG, "LittleFS at /flash: %u/%u bytes used",
                 (unsigned)used, (unsigned)tot);
    }
    return ESP_OK;
}

bool flashfs_ready(void)
{
    return s_fs_mounted;
}

void flashfs_info(size_t *total, size_t *used)
{
    size_t tot = 0, usd = 0;
    esp_littlefs_info("littlefs", &tot, &usd);
    if (total) {
        *total = tot;
    }
    if (used) {
        *used = usd;
    }
}

/* /flash 안으로 정규화한다. ".." 로 루트를 빠져나가면 false. */
bool flashfs_path(const char *in, char *out, size_t n)
{
    char tmp[160];
    const char *p = in ? in : "";
    while (*p == '/') {
        ++p;
    }
    if (strncmp(p, "flash/", 6) == 0) {
        p += 6;
    } else if (strcmp(p, "flash") == 0) {
        p += 5;
    }
    if (strlen(p) >= sizeof(tmp)) {
        return false;
    }
    snprintf(tmp, sizeof(tmp), "%s", p);

    /* 세그먼트 검사: 빈 세그먼트/./.. 거부 */
    char norm[160];
    size_t o = 0;
    norm[0] = '\0';
    const char *s = tmp;
    while (*s) {
        const char *e = strchr(s, '/');
        size_t len = e ? (size_t)(e - s) : strlen(s);
        if (len == 0 || (len == 1 && s[0] == '.')) {
            /* 건너뜀 */
        } else if (len == 2 && s[0] == '.' && s[1] == '.') {
            return false;
        } else {
            if (o + len + 2 >= sizeof(norm)) {
                return false;
            }
            if (o) {
                norm[o++] = '/';
            }
            memcpy(norm + o, s, len);
            o += len;
            norm[o] = '\0';
        }
        if (!e) {
            break;
        }
        s = e + 1;
    }
    if (snprintf(out, n, "%s/%s", FLASH_ROOT, norm) >= (int)n) {
        return false;
    }
    return true;
}

int flashfs_size(const char *path)
{
    char full[176];
    if (!flashfs_path(path, full, sizeof(full))) {
        return -1;
    }
    struct stat st;
    if (stat(full, &st) != 0 || S_ISDIR(st.st_mode)) {
        return -1;
    }
    return (int)st.st_size;
}

bool flashfs_read_file(const char *path, char *buf, size_t cap, size_t *len)
{
    char full[176];
    if (!flashfs_path(path, full, sizeof(full))) {
        return false;
    }
    FILE *f = fopen(full, "rb");
    if (!f) {
        return false;
    }
    size_t got = fread(buf, 1, cap - 1, f);
    fclose(f);
    if (buf) {
        buf[got] = '\0';
    }
    if (len) {
        *len = got;
    }
    return true;
}

bool flashfs_write_file(const char *path, const char *data, size_t len,
                        bool append)
{
    char full[176];
    if (!flashfs_path(path, full, sizeof(full))) {
        return false;
    }
    if (!append) {
        /* 임시 파일에 다 쓴 뒤 rename: 저장 중 리셋되어도 원본이 남는다 */
        char tmp[192];
        snprintf(tmp, sizeof(tmp), "%s.tmp", full);
        FILE *f = fopen(tmp, "wb");
        if (!f) {
            return false;
        }
        size_t wr = len ? fwrite(data, 1, len, f) : 0;
        bool err = (ferror(f) != 0);
        fclose(f);
        if (wr != len || err) {
            remove(tmp);
            return false;
        }
        if (rename(tmp, full) != 0) {
            remove(tmp);
            return false;
        }
        return true;
    }
    FILE *f = fopen(full, "ab");
    if (!f) {
        return false;
    }
    size_t wr = len ? fwrite(data, 1, len, f) : 0;
    bool err = (ferror(f) != 0);
    fclose(f);
    return wr == len && !err;
}

bool flashfs_remove(const char *path)
{
    char full[176];
    if (!flashfs_path(path, full, sizeof(full))) {
        return false;
    }
    struct stat st;
    if (stat(full, &st) != 0) {
        return false;
    }
    if (!S_ISDIR(st.st_mode)) {
        return remove(full) == 0;
    }
    /* 폴더: 안쪽을 먼저 지운다 (깊이 2단계면 충분) */
    DIR *d = opendir(full);
    if (!d) {
        return false;
    }
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) {
            continue;
        }
        char sub[200];
        snprintf(sub, sizeof(sub), "%s/%s", path, ent->d_name);
        flashfs_remove(sub);
    }
    closedir(d);
    return rmdir(full) == 0;
}

bool flashfs_mkdir(const char *path)
{
    char full[176];
    if (!flashfs_path(path, full, sizeof(full))) {
        return false;
    }
    if (mkdir(full, 0777) == 0) {
        return true;
    }
    return errno == EEXIST;
}

bool flashfs_rename(const char *from, const char *to)
{
    char a[176], b[176];
    if (!flashfs_path(from, a, sizeof(a)) || !flashfs_path(to, b, sizeof(b))) {
        return false;
    }
    return rename(a, b) == 0;
}

uint32_t flashfs_crc(const void *data, size_t len)
{
    static uint32_t table[256];
    static bool init;
    if (!init) {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) {
                c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            }
            table[i] = c;
        }
        init = true;
    }
    uint32_t c = 0xFFFFFFFFu;
    const uint8_t *p = (const uint8_t *)data;
    for (size_t i = 0; i < len; ++i) {
        c = table[(c ^ p[i]) & 0xFF] ^ (c >> 8);
    }
    return c ^ 0xFFFFFFFFu;
}

static int entry_cmp(const void *a, const void *b)
{
    const flashfs_entry_t *x = (const flashfs_entry_t *)a;
    const flashfs_entry_t *y = (const flashfs_entry_t *)b;
    if (x->dir != y->dir) {
        return x->dir ? -1 : 1;
    }
    return strcasecmp(x->name, y->name);
}

int flashfs_list(const char *dir, flashfs_entry_t *out, int max)
{
    char full[176];
    if (!flashfs_path(dir, full, sizeof(full))) {
        return 0;
    }
    DIR *d = opendir(full);
    if (!d) {
        return 0;
    }
    int n = 0;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL && n < max) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) {
            continue;
        }
        if (ent->d_name[0] == '.') {
            continue;   /* .trust / .enabled 등 내부 파일 */
        }
        char sub[200];
        snprintf(sub, sizeof(sub), "%s/%s", dir, ent->d_name);
        char fullsub[176];
        if (!flashfs_path(sub, fullsub, sizeof(fullsub))) {
            continue;
        }
        struct stat st;
        if (stat(fullsub, &st) != 0) {
            continue;
        }
        snprintf(out[n].name, sizeof(out[n].name), "%s", ent->d_name);
        out[n].dir = S_ISDIR(st.st_mode);
        out[n].size = out[n].dir ? 0 : (uint32_t)st.st_size;
        ++n;
    }
    closedir(d);
    qsort(out, n, sizeof(out[0]), entry_cmp);
    return n;
}
