/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * 부팅 스플래시 화면 + 복구 메뉴.
 * 좌상단 빌드번호, 우하단 버전, 중앙 워드마크.
 * 라디오 초기화가 끝나면 page_radio()가 화면을 덮어쓴다.
 *
 * 복구 메뉴:
 *   스플래시가 떠 있는 동안 엔코더를 누르면 RECOVERY 메뉴가 열린다.
 *   CONTINUE BOOT / FACTORY RESET(설정 전체 삭제 후 재부팅) 선택 가능.
 */
#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_system.h"
#include "esp_timer.h"
#include "driver/gpio.h"

#include "board.h"
#include "encoder.h"
#include "storage.h"

#include "display.h"
#include "lang.h"
#include "ui.h"
#include "app.h"

#include "splash.h"
#include "ui_shell.h"

/* 스플래시 한 장 (reveal 0..3: 워드마크가 왼쪽에서 드러나는 정도) */
static void splash_draw(int reveal)
{
    display_fill_screen(UI_BG);

    const char *mark = "miniradio";
    int mw = (int)display_text_width(mark, DISPLAY_FONT_LARGE);
    int mx = (UI_W - mw) / 2;
    int my = 54;
    int vis = mw * reveal / 3;
    if (vis > 1) {
        display_set_clip((int16_t)mx, (int16_t)my, (uint16_t)vis, 34);
        display_draw_text((int16_t)mx, (int16_t)my, mark, DISPLAY_FONT_LARGE,
                          UI_FG, UI_BG, DISPLAY_DATUM_TL);
        display_clear_clip();
    }
    if (reveal >= 3) {
        display_draw_text(UI_W / 2, 88, "v2", DISPLAY_FONT_SMALL, UI_ACC_HI,
                          UI_BG, DISPLAY_DATUM_TC);
    }

    char gb[48];
    snprintf(gb, sizeof(gb), "GNBD %s", app_version_short());
    display_draw_text(UI_W / 2, 142, gb, DISPLAY_FONT_TINY, UI_MUTED, UI_BG,
                      DISPLAY_DATUM_TC);
    display_draw_text(UI_W / 2, 154, app_build_no(), DISPLAY_FONT_TINY,
                      UI_MUTED, UI_BG, DISPLAY_DATUM_TC);
}

void splash_show(void)
{
    if (!s_anim_on) {
        splash_draw(3);
        display_flush();
        return;
    }
    /* 가벼운 3단계 페이드인 (부팅을 붙잡지 않는다) */
    for (int i = 1; i <= 3; ++i) {
        splash_draw(i);
        display_flush();
    }
}

/* 부팅 단계 표시: 실제로 끝난 단계만 그린다 */
void splash_progress(const char *label, int pct)
{
    const int x = 60;
    const int y = 118;
    const int w = UI_W - 120;
    const int h = 4;
    if (pct < 0) { pct = 0; }
    if (pct > 100) { pct = 100; }
    display_fill_round_rect((int16_t)x, (int16_t)y, (uint16_t)w, (uint16_t)h,
                            2, UI_TRACK);
    int fw = (w - 2) * pct / 100;
    if (fw > 0) {
        display_fill_round_rect((int16_t)(x + 1), (int16_t)(y + 1),
                                (uint16_t)fw, (uint16_t)(h - 2), 1, UI_ACC);
    }
    {
        /* 단계 문구 대신 한 줄만: 언어팩이 있으면 그 언어로 */
        const char *msg = lang_str("boot.loading", "Loading...");
        display_fill_rect(0, (int16_t)(y + 7), UI_W, 12, UI_BG);
        display_draw_text(UI_W / 2, (int16_t)(y + 8), msg,
                          DISPLAY_FONT_TINY, UI_MUTED, UI_BG,
                          DISPLAY_DATUM_TC);
    }
    (void)label;
    display_flush();
}

/* ------------------------------------------------------------ 복구 메뉴 */

static bool splash_btn_down(void)
{
    return gpio_get_level((gpio_num_t)BOARD_ENC_PUSH_GPIO) == 0;
}

static void splash_wait_btn_release(void)
{
    int64_t t0 = esp_timer_get_time();
    while (splash_btn_down() && (esp_timer_get_time() - t0) < 3000000) {
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

static int splash_menu_2(const char *title, const char *l1, const char *l2,
                         const char *hint, int cur)
{
    display_fill_screen(UI_BG);
    display_fill_rect(0, 0, UI_W, 22, UI_PANEL);
    display_draw_text(10, 7, title, DISPLAY_FONT_SMALL, UI_FG, UI_PANEL,
                      DISPLAY_DATUM_TL);
    display_draw_text(UI_W - 10, 8, hint, DISPLAY_FONT_TINY, UI_MUTED,
                      UI_PANEL, DISPLAY_DATUM_TR);

    const char *items[2] = { l1, l2 };
    for (int i = 0; i < 2; ++i) {
        int y = 54 + i * 34;
        bool on = (i == cur);
        display_fill_round_rect(10, (int16_t)y, UI_W - 20, 28, 10,
                                on ? UI_HSEL : UI_PANEL);
        display_draw_text(22, (int16_t)(y + 6), items[i], DISPLAY_FONT_SMALL,
                          on ? UI_ACC_HI : UI_FG,
                          on ? UI_HSEL : UI_PANEL, DISPLAY_DATUM_TL);
    }
    display_flush();
    return cur;
}

static void splash_confirm_draw(int cur)
{
    display_fill_screen(UI_BG);
    display_fill_rect(0, 0, UI_W, 22, UI_PANEL);
    display_draw_text(10, 7, "FACTORY RESET", DISPLAY_FONT_SMALL, UI_WARN,
                      UI_PANEL, DISPLAY_DATUM_TL);

    display_draw_text(10, 34, "Erase all settings (NVS only)?",
                      DISPLAY_FONT_SMALL, UI_FG, UI_BG, DISPLAY_DATUM_TL);
    display_draw_text(10, 52, "Presets, ATS, Wi-Fi, configs",
                      DISPLAY_FONT_TINY, UI_MUTED, UI_BG, DISPLAY_DATUM_TL);

    const char *items[2] = { "CANCEL", "RESET" };
    for (int i = 0; i < 2; ++i) {
        int x = 40 + i * 140;
        bool on = (i == cur);
        display_fill_round_rect((int16_t)x, 104, 100, 30, 10,
                                on ? (i ? UI_RED : UI_HSEL) : UI_PANEL);
        display_draw_text((int16_t)(x + 50), 111, items[i],
                          DISPLAY_FONT_SMALL, on ? UI_FG : UI_MUTED,
                          on ? (i ? UI_RED : UI_HSEL) : UI_PANEL,
                          DISPLAY_DATUM_TC);
    }
    display_flush();
}

static void splash_reset_progress(void)
{
    static const char *const steps[] = {
        "Stopping radio", "Clearing settings", "Erasing presets",
        "Resetting Wi-Fi", "Rebooting"
    };
    const int total = (int)(sizeof(steps) / sizeof(steps[0]));

    display_fill_screen(UI_BG);
    display_fill_rect(0, 0, UI_W, 22, UI_PANEL);
    display_draw_text(10, 7, "FACTORY RESET IN PROGRESS", DISPLAY_FONT_SMALL,
                      UI_WARN, UI_PANEL, DISPLAY_DATUM_TL);
    display_draw_text(10, 26, "DO NOT POWER OFF", DISPLAY_FONT_SMALL, UI_RED,
                      UI_BG, DISPLAY_DATUM_TL);

    for (int i = 0; i < total; ++i) {
        int y = 52 + i * 20;
        display_draw_text(18, (int16_t)(y + 4), ">", DISPLAY_FONT_TINY,
                          UI_ACC_HI, UI_BG, DISPLAY_DATUM_TL);
        display_draw_text(32, y, steps[i], DISPLAY_FONT_SMALL, UI_FG, UI_BG,
                          DISPLAY_DATUM_TL);
        display_flush();
        if (i == 1) {
            storage_factory_reset();
        }
        vTaskDelay(pdMS_TO_TICKS(220));
    }
    display_flush();
    vTaskDelay(pdMS_TO_TICKS(150));
    esp_restart();
}

static void splash_recovery_menu(void)
{
    int cur = 0;
    splash_menu_2("RECOVERY", "CONTINUE BOOT", "FACTORY RESET",
                  "turn: select   press: ok", cur);

    for (;;) {
        if (encoder_get_delta() != 0) {
            cur ^= 1;
            splash_menu_2("RECOVERY", "CONTINUE BOOT", "FACTORY RESET",
                          "turn: select   press: ok", cur);
            vTaskDelay(pdMS_TO_TICKS(120));
        }
        if (splash_btn_down()) {
            splash_wait_btn_release();
            if (cur == 0) {
                return;
            }
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }

    int sel = 0;
    splash_confirm_draw(sel);
    for (;;) {
        if (encoder_get_delta() != 0) {
            sel ^= 1;
            splash_confirm_draw(sel);
            vTaskDelay(pdMS_TO_TICKS(120));
        }
        if (splash_btn_down()) {
            splash_wait_btn_release();
            if (sel == 1) {
                splash_reset_progress();
            }
            return;
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

void splash_service_input(void)
{
    /* 스플래시가 떠 있는 동안 클릭하면 복구 메뉴 */
    int64_t t0 = esp_timer_get_time();
    while ((esp_timer_get_time() - t0) < 1500000) {
        if (splash_btn_down()) {
            splash_wait_btn_release();
            splash_recovery_menu();
            return;
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}
