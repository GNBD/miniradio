/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * UI request queue: one owner (the main loop) draws, everybody else asks.
 *
 * This source file is licensed under the MIT License.
 */
#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_log.h"

#include "display.h"
#include "app.h"
#include "ui.h"
#include "ui_queue.h"
#include "ui_files.h"
#include "ui_addons.h"
#include "ui_lang.h"
#include "addons.h"

static const char *TAG = "uiqueue";

#define UI_REQ_Q_LEN  16
#define UI_REQ_TEXT   48

typedef struct {
    uint8_t kind;
    uint8_t arg;
    char    text[UI_REQ_TEXT];
} ui_req_t;

static QueueHandle_t s_q;
static uint32_t s_dropped;

void ui_req_init(void)
{
    if (!s_q) {
        s_q = xQueueCreate(UI_REQ_Q_LEN, sizeof(ui_req_t));
    }
}

bool ui_req_push(uint8_t kind, uint8_t arg, const char *text)
{
    if (!s_q) {
        return false;
    }
    ui_req_t r;
    memset(&r, 0, sizeof(r));
    r.kind = kind;
    r.arg = arg;
    if (text) {
        snprintf(r.text, sizeof(r.text), "%s", text);
    }
    if (xQueueSend(s_q, &r, 0) != pdTRUE) {
        ++s_dropped;
        return false;
    }
    return true;
}

uint32_t ui_req_dropped(void)
{
    return s_dropped;
}

/* 메인 루프(화면 소유 태스크)에서만 호출한다. */
int ui_req_drain(void)
{
    int n = 0;
    if (!s_q || !display_owner_is_current()) {
        return 0;
    }
    ui_req_t r;
    while (xQueueReceive(s_q, &r, 0) == pdTRUE) {
        switch (r.kind) {
        case UI_REQ_REDRAW_TOP:
            ui_refresh_top();
            display_flush();
            break;
        case UI_REQ_TOAST:
            toast(r.text);
            break;
        case UI_REQ_FAV_REDRAW:
            if (s_hmi == HMI_FAV) {
                fav_side_draw();
                display_flush();
            }
            break;
        case UI_REQ_OPEN_SCREEN:
            switch (r.arg) {
            case UI_SCREEN_FILES:  files_open(0); break;
            case UI_SCREEN_ADDONS: addons_open(); break;
            case UI_SCREEN_LANG:   lang_open(); break;
            case UI_SCREEN_RADIO:  page_radio(); break;
            case UI_SCREEN_MENU:   page_menu(); break;
            default: break;
            }
            break;
        case UI_REQ_FLUSH:
            display_flush();
            break;
        case UI_REQ_REDRAW_CURRENT:
            ui_refresh_top();
            display_flush();
            break;
        case UI_REQ_RUN_ADDON:
            addons_run_path(r.text);
            break;
        default:
            ESP_LOGW(TAG, "unknown request %u", (unsigned)r.kind);
            break;
        }
        ++n;
    }
    return n;
}
