/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 *
 * EC11 엔코더 + 푸시 버튼 (ESP-IDF).
 *   - A/B는 PCNT 하드웨어 4배 디코드(디텐트당 4카운트)
 *   - 버튼은 GPIO 21, active low + 내부 풀업
 *   - 길게(550 ms) 누르면 longpress를 한 번만 보낸다
 */
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "driver/pulse_cnt.h"
#include "driver/gpio.h"
#include "esp_log.h"

#include "board.h"
#include "ats_input.h"

static const char *TAG = "input";

static pcnt_unit_handle_t s_unit;
static int32_t s_last;
static int32_t s_remain;

static bool     s_btn;
static uint32_t s_btn_at;
static bool     s_long_sent;

void ats_input_init(void)
{
    s_btn = false;
    s_long_sent = false;
    s_last = 0;
    s_remain = 0;

    pcnt_unit_config_t u = {
        .high_limit = 30000,
        .low_limit  = -30000,
    };

    if (pcnt_new_unit(&u, &s_unit) != ESP_OK) {
        ESP_LOGE(TAG, "pcnt unit failed");
        s_unit = NULL;
        return;
    }

    pcnt_chan_config_t ca = {
        .edge_gpio_num  = ATS_PIN_ENC_A,
        .level_gpio_num = ATS_PIN_ENC_B,
    };
    pcnt_chan_config_t cb = {
        .edge_gpio_num  = ATS_PIN_ENC_B,
        .level_gpio_num = ATS_PIN_ENC_A,
    };

    pcnt_channel_handle_t cha = NULL;
    pcnt_channel_handle_t chb = NULL;

    if (pcnt_new_channel(s_unit, &ca, &cha) != ESP_OK ||
        pcnt_new_channel(s_unit, &cb, &chb) != ESP_OK) {
        ESP_LOGE(TAG, "pcnt channel failed");
        return;
    }

    /* 4배 디코드: 네 가지 전이마다 ±1 */
    pcnt_channel_set_edge_action(cha, PCNT_CHANNEL_EDGE_ACTION_DECREASE,
                                 PCNT_CHANNEL_EDGE_ACTION_INCREASE);
    pcnt_channel_set_level_action(cha, PCNT_CHANNEL_LEVEL_ACTION_KEEP,
                                  PCNT_CHANNEL_LEVEL_ACTION_INVERSE);
    pcnt_channel_set_edge_action(chb, PCNT_CHANNEL_EDGE_ACTION_INCREASE,
                                 PCNT_CHANNEL_EDGE_ACTION_DECREASE);
    pcnt_channel_set_level_action(chb, PCNT_CHANNEL_LEVEL_ACTION_KEEP,
                                  PCNT_CHANNEL_LEVEL_ACTION_INVERSE);

    pcnt_unit_add_watch_point(s_unit, 29000);
    pcnt_unit_add_watch_point(s_unit, -29000);

    pcnt_unit_enable(s_unit);
    pcnt_unit_clear_count(s_unit);
    pcnt_unit_start(s_unit);
}

static int32_t read_pcnt(void)
{
    if (s_unit == NULL) {
        return 0;
    }

    int count = 0;
    if (pcnt_unit_get_count(s_unit, &count) != ESP_OK) {
        return 0;
    }

    /* 워치 포인트를 넘으면 하드웨어가 되감는다. 큰 이동은 무시한다. */
    int32_t d = (int32_t)count - s_last;
    s_last = count;

    if (d > 2000 || d < -2000) {
        return 0;
    }

    return d;
}

void ats_input_poll(ats_input_ev_t *ev, uint32_t now_ms)
{
    memset(ev, 0, sizeof(*ev));

    int32_t raw = read_pcnt();

    /* 방향이 바뀌면 남은 반카운트를 버린다 */
    if (raw != 0 && ((s_remain > 0 && raw < 0) || (s_remain < 0 && raw > 0))) {
        s_remain = 0;
    }

    s_remain += raw;

    int32_t detent = s_remain / 4;
    s_remain -= detent * 4;
    ev->delta = detent;

    bool down = (ats_mini_enc_pins() & 4) != 0;

    if (down && !s_btn) {
        s_btn = true;
        s_btn_at = now_ms;
        s_long_sent = false;
    } else if (down && s_btn) {
        if (!s_long_sent && (now_ms - s_btn_at) >= INPUT_LONG_MS) {
            s_long_sent = true;
            ev->longpress = true;
        }
    } else if (!down && s_btn) {
        s_btn = false;

        if (!s_long_sent && (now_ms - s_btn_at) >= 30 &&
            (now_ms - s_btn_at) < INPUT_LONG_MS) {
            ev->click = true;
        }
    }

    ev->down = down;
}
