/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * Internet audio engine: HTTP(S) MP3 stream decoded by minimp3 into an I2S DAC.
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "driver/i2s_std.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"

#include "minimp3.h"
#include "audio_stream.h"

static const char *TAG = "astream";

#define IN_CAP   8192
#define OUT_RATE 44100
#define STREAM_STACK (8 * 1024)

static i2s_chan_handle_t s_tx;
static TaskHandle_t      s_task;
static volatile bool     s_run;
static char              s_url[256];
static int               s_vol = 100;
static int               s_rate = OUT_RATE;

static esp_err_t i2s_apply_rate(int rate)
{
    if (!s_tx) {
        return ESP_ERR_INVALID_STATE;
    }
    i2s_channel_disable(s_tx);
    i2s_std_clk_config_t clk = I2S_STD_CLK_DEFAULT_CONFIG((uint32_t)rate);
    esp_err_t e = i2s_channel_reconfig_std_clock(s_tx, &clk);
    i2s_channel_enable(s_tx);
    s_rate = rate;
    return e;
}

esp_err_t audio_stream_setup(int bclk, int lrck, int din, int mclk, int rate)
{
    if (s_tx) {
        return ESP_OK;
    }
    if (bclk < 0 || lrck < 0 || din < 0) {
        return ESP_ERR_INVALID_ARG;
    }
    if (rate <= 0) {
        rate = OUT_RATE;
    }
    i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO,
                                                      I2S_ROLE_MASTER);
    cc.dma_desc_num = 6;
    cc.dma_frame_num = 240;
    esp_err_t e = i2s_new_channel(&cc, &s_tx, NULL);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "i2s_new_channel %d", (int)e);
        s_tx = NULL;
        return e;
    }
    i2s_std_config_t sc = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG((uint32_t)rate),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(
                        I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = (mclk >= 0) ? (gpio_num_t)mclk : I2S_GPIO_UNUSED,
            .bclk = (gpio_num_t)bclk,
            .ws   = (gpio_num_t)lrck,
            .dout = (gpio_num_t)din,
            .din  = I2S_GPIO_UNUSED,
            .invert_flags = { false, false, false },
        },
    };
    e = i2s_channel_init_std_mode(s_tx, &sc);
    if (e == ESP_OK) {
        e = i2s_channel_enable(s_tx);
    }
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "i2s init %d", (int)e);
        i2s_del_channel(s_tx);
        s_tx = NULL;
        return e;
    }
    s_rate = rate;
    ESP_LOGI(TAG, "I2S ready bclk=%d lrck=%d din=%d mclk=%d %d Hz",
             bclk, lrck, din, mclk, rate);
    return ESP_OK;
}

static void stream_task(void *arg)
{
    (void)arg;
    uint8_t *in = heap_caps_malloc(IN_CAP, MALLOC_CAP_SPIRAM);
    static int16_t pcm[1152 * 2];
    if (!in) {
        goto out;
    }
    esp_http_client_config_t cfg = {
        .url = s_url,
        .timeout_ms = 10000,
        .buffer_size = 4096,
        .buffer_size_tx = 1024,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .keep_alive_enable = true,
    };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) {
        ESP_LOGE(TAG, "http init failed");
        goto out;
    }
    if (esp_http_client_open(c, 0) != ESP_OK) {
        ESP_LOGE(TAG, "open failed");
        esp_http_client_cleanup(c);
        goto out;
    }
    esp_http_client_fetch_headers(c);
    ESP_LOGI(TAG, "streaming %s", s_url);

    mp3dec_t dec;
    mp3dec_init(&dec);
    int have = 0;
    int stall = 0;
    while (s_run) {
        if (have < IN_CAP - 2048) {
            int r = esp_http_client_read(c, (char *)in + have, IN_CAP - have);
            if (r > 0) {
                have += r;
                stall = 0;
            } else {
                if (!s_run) {
                    break;
                }
                if (++stall > 5) {
                    ESP_LOGW(TAG, "stream ended/stalled (r=%d)", r);
                    break;
                }
                vTaskDelay(pdMS_TO_TICKS(20));
                continue;
            }
        }
        int off = 0;
        while (off < have) {
            mp3dec_frame_info_t info;
            int samples = mp3dec_decode_frame(&dec, in + off, have - off, pcm,
                                              &info);
            if (info.frame_bytes == 0) {
                break;   /* 더 많은 데이터 필요 */
            }
            off += info.frame_offset + info.frame_bytes;
            if (samples <= 0) {
                continue;
            }
            if (info.hz > 0 && info.hz != s_rate) {
                i2s_apply_rate(info.hz);
            }
            /* 볼륨 + (모노면 스테레오 복제) */
            int ch = info.channels;
            int vol = s_vol < 0 ? 0 : (s_vol > 100 ? 100 : s_vol);
            int32_t tmp[1152 * 2];
            int n = samples * ch;
            for (int i = 0; i < n; ++i) {
                tmp[i] = ((int32_t)pcm[i] * vol) / 100;
            }
            const int16_t *out = (const int16_t *)tmp;
            size_t wr = 0;
            if (ch == 2) {
                i2s_channel_write(s_tx, out, (size_t)n * 2, &wr, 1000);
            } else {
                for (int i = 0; i < samples; ++i) {
                    pcm[2 * i] = (int16_t)tmp[i];
                    pcm[2 * i + 1] = (int16_t)tmp[i];
                }
                i2s_channel_write(s_tx, pcm, (size_t)samples * 4, &wr, 1000);
            }
        }
        if (off > 0) {
            have -= off;
            if (have > 0) {
                memmove(in, in + off, (size_t)have);
            }
        } else if (have >= IN_CAP) {
            /* 프레임을 못 찾음: 앞 절반 버려 재동기화 */
            have = IN_CAP / 2;
            memmove(in, in + IN_CAP / 2, (size_t)have);
        }
    }
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
out:
    if (in) {
        heap_caps_free(in);
    }
    s_task = NULL;
    s_run = false;
    vTaskDelete(NULL);
}

esp_err_t audio_stream_play(const char *url)
{
    if (!url || !url[0]) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_tx) {
        return ESP_ERR_INVALID_STATE;   /* audio_stream_setup 먼저 */
    }
    audio_stream_stop();
    vTaskDelay(pdMS_TO_TICKS(30));
    snprintf(s_url, sizeof(s_url), "%s", url);
    s_run = true;
    BaseType_t r = xTaskCreatePinnedToCore(stream_task, "astream",
                                           STREAM_STACK, NULL, 5, &s_task, 0);
    if (r != pdPASS) {
        s_run = false;
        s_task = NULL;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

void audio_stream_stop(void)
{
    s_run = false;
    for (int i = 0; i < 100 && s_task; ++i) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

void audio_stream_release(void)
{
    audio_stream_stop();
    if (s_tx) {
        i2s_channel_disable(s_tx);
        i2s_del_channel(s_tx);
        s_tx = NULL;
    }
    s_vol = 100;
}

void audio_stream_set_volume(int pct)
{
    s_vol = pct < 0 ? 0 : (pct > 100 ? 100 : pct);
}

bool audio_stream_active(void)
{
    return s_task != NULL && s_run;
}
