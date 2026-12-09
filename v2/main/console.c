/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * USB-Serial/JTAG console for /flash:
 *
 *   mrput <path>      read lines until "mrend" and write them to /flash/<path>
 *   mrls [dir]        list a folder (default: root)
 *   mrdel <path>      delete a file or folder
 *   mrhelp            the four lines above
 *
 * The console runs on its own task and never blocks the UI. A transfer that is
 * interrupted simply stays a partial file, which the file manager can delete.
 * Paths are confined to /flash by flashfs_path().
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"

#include "flashfs.h"
#include "console.h"
#include "app.h"
#include "ui_files.h"
#include "ui_addons.h"
#include "ui_lang.h"
#include "addons.h"
#include "ui_queue.h"

static const char *TAG = "console";

#define LINE_MAX 160
#define PUT_MAX  (32 * 1024)

static char *s_put;

static void out(const char *s)
{
    usb_serial_jtag_write_bytes(s, strlen(s), pdMS_TO_TICKS(50));
}

static void prompt(void)
{
    out("mr> ");
}

/* 한 줄을 blocking 으로 읽는다 (CR/LF 처리). */
static int read_line(char *dst, int max)
{
    int len = 0;
    while (1) {
        char c;
        if (usb_serial_jtag_read_bytes(&c, 1, portMAX_DELAY) != 1) {
            continue;
        }
        if (c == '\r') {
            continue;
        }
        if (c == '\n') {
            dst[len] = '\0';
            return len;
        }
        if (len < max - 1) {
            dst[len++] = c;
        }
    }
}

static void cmd_ls(const char *arg)
{
    static flashfs_entry_t list[FLASHFS_MAX_ENTRIES];
    char buf[96];
    const char *dir = (arg && arg[0]) ? arg : "";
    int n = flashfs_list(dir, list, FLASHFS_MAX_ENTRIES);
    size_t tot = 0, used = 0;
    flashfs_info(&tot, &used);
    snprintf(buf, sizeof(buf), "/flash/%s  %d item(s)  %u/%u KB\r\n", dir, n,
             (unsigned)(used / 1024), (unsigned)(tot / 1024));
    out(buf);
    for (int i = 0; i < n; ++i) {
        if (list[i].dir) {
            snprintf(buf, sizeof(buf), "  <DIR>  %s\r\n", list[i].name);
        } else {
            snprintf(buf, sizeof(buf), "  %6u  %s\r\n",
                     (unsigned)list[i].size, list[i].name);
        }
        out(buf);
    }
}

static void cmd_del(const char *arg)
{
    if (!arg || !arg[0]) {
        out("usage: mrdel <path>\r\n");
        return;
    }
    out(flashfs_remove(arg) ? "deleted\r\n" : "not found\r\n");
}

static void cmd_put(const char *path)
{
    char line[LINE_MAX];
    char msg[96];
    size_t len = 0;

    if (!path || !path[0]) {
        out("usage: mrput <path>  (end with mrend)\r\n");
        return;
    }
    if (flashfs_size(path) >= 0) {
        snprintf(msg, sizeof(msg), "overwrite %s? type yes\r\n", path);
        out(msg);
        read_line(line, sizeof(line));
        if (strcmp(line, "yes") != 0) {
            out("cancelled\r\n");
            return;
        }
    }
    if (!s_put) {
        s_put = heap_caps_malloc(PUT_MAX + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!s_put) {
            out("no memory\r\n");
            return;
        }
    }
    while (1) {
        read_line(line, sizeof(line));
        if (strcmp(line, "mrend") == 0) {
            bool ok = flashfs_write_file(path, s_put, len, false);
            snprintf(msg, sizeof(msg), "%s: %u bytes\r\n",
                     ok ? "stored" : "failed", (unsigned)len);
            out(msg);
            return;
        }
        size_t ll = strlen(line);
        if (len + ll + 1 > PUT_MAX) {
            out("too large (32 KB)\r\n");
            return;
        }
        memcpy(s_put + len, line, ll);
        len += ll;
        s_put[len++] = '\n';
    }
}

static void exec_line(char *line)
{
    char *arg = strchr(line, ' ');
    if (arg) {
        *arg++ = '\0';
        while (*arg == ' ') {
            ++arg;
        }
    }
    if (strcmp(line, "mrls") == 0 || strcmp(line, "ls") == 0) {
        cmd_ls(arg);
    } else if (strcmp(line, "mrdel") == 0 || strcmp(line, "rm") == 0) {
        cmd_del(arg);
    } else if (strcmp(line, "mrput") == 0 || strcmp(line, "put") == 0) {
        cmd_put(arg);
    } else if (strcmp(line, "mrscreen") == 0) {
        /* 개발용: 화면을 직접 연다 (시리얼 콘솔)
           콘솔 태스크는 화면 소유자가 아니므로 메인 루프에 요청만 넣는다. */
        uint8_t scr = 0xFF;
        if (!arg) {
            out("usage: mrscreen files|addons|lang|radio|menu\r\n");
        } else if (strcmp(arg, "files") == 0) {
            scr = UI_SCREEN_FILES;
        } else if (strcmp(arg, "addons") == 0) {
            scr = UI_SCREEN_ADDONS;
        } else if (strcmp(arg, "lang") == 0) {
            scr = UI_SCREEN_LANG;
        } else if (strcmp(arg, "radio") == 0) {
            scr = UI_SCREEN_RADIO;
        } else if (strcmp(arg, "menu") == 0) {
            scr = UI_SCREEN_MENU;
        } else {
            out("unknown screen\r\n");
        }
        if (scr != 0xFF) {
            out(ui_req_push(UI_REQ_OPEN_SCREEN, scr, NULL) ? "ok\r\n"
                                                           : "busy\r\n");
        }
    } else if (strcmp(line, "mrwifi") == 0) {
        /* 개발용 Wi-Fi 진단 */
        char buf[160];
        if (arg && strcmp(arg, "scan") == 0) {
            wifi_scan_start();
            out("scan started\r\n");
        } else {
            snprintf(buf, sizeof(buf),
                     "mode=%u started=%d sta=%d scan_run=%u done=%d n=%u "
                     "int=%u blk=%u err=%s\r\n",
                     (unsigned)s_wifi_mode, (int)s_wifi_started,
                     (int)s_sta_connected, (unsigned)s_scan_running,
                     (int)s_scan_done, (unsigned)s_scan_n,
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                     (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
                     s_wifi_err);
            out(buf);
        }
    } else if (strcmp(line, "mrcrash") == 0) {
        /* 개발용: 의도적 패닉으로 coredump/오류 화면 경로를 검증한다 */
        out("crashing...\r\n");
        vTaskDelay(pdMS_TO_TICKS(150));
        abort();
    } else if (strcmp(line, "mraddon") == 0) {
        char rel[96];
        snprintf(rel, sizeof(rel), "addons/%s", arg ? arg : "");
        out(ui_req_push(UI_REQ_RUN_ADDON, 0, rel) ? "queued\r\n" : "busy\r\n");
    } else if (line[0]) {
        out("mrput / mrls / mrdel / mrscreen / mrwifi / mrcrash\r\n");
    }
    prompt();
}

static void console_task(void *arg)
{
    char line[LINE_MAX];
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(2000));
    usb_serial_jtag_driver_config_t cfg = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    if (usb_serial_jtag_driver_install(&cfg) != ESP_OK) {
        ESP_LOGW(TAG, "usb serial driver already installed");
    } else {
        usb_serial_jtag_vfs_use_driver();
    }
    out("\r\n/flash console ready - mrput <path> ... mrend, mrls, mrdel\r\n");
    prompt();
    while (1) {
        read_line(line, sizeof(line));
        exec_line(line);
    }
}

void mr_console_start(void)
{
    xTaskCreate(console_task, "mr_console", 4096, NULL, 3, NULL);
}
