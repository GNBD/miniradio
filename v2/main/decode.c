/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * Decoder front end.
 *
 * Two tasks live here: a sampling task that owns the ADC and a decode task
 * that runs the DSP chain on completed windows.  Neither one touches the
 * display; the UI copies a snapshot when it wants to draw.  All working
 * memory (audio window, FFT waterfall, result ring) is taken once from PSRAM
 * and kept for the lifetime of the firmware, so entering a decoder never
 * allocates.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"

#include "app.h"
#include "decode.h"
#include "dsp/dsp.h"
#include "dsp/mode_ft8.h"
#include "dsp/mode_js8.h"
#include "dsp/mode_olivia.h"
#include "dsp/mode_psk31.h"
#include "dsp/mode_text.h"
#include "dsp/mode_wspr.h"
#include "flashfs.h"
#include "hmi.h"
#include "storage.h"
#include "weather.h"

#define DECODE_BLOCK 160          /* 20 ms at 8 kHz */
#define DECODE_FS DSP_FS
#define TEXT_CAP 2048
#define RESULT_RING 100
#define MAX_SLOT_SEC 112          /* WSPR is the longest window */

#define SSTV_W 160
#define SSTV_H 120

typedef enum {
    DEC_CW = 0, DEC_RTTY, DEC_FT4, DEC_FT8, DEC_SSTV,
    DEC_PSK31, DEC_WSPR, DEC_JS8, DEC_OLIVIA
} decode_id_t;

static const char *const s_mode_names[] = {
    "CW", "RTTY", "FT4", "FT8", "SSTV", "PSK31", "WSPR", "JS8", "Olivia",
};

/* --------------------------------------------------------------- state */

static volatile bool s_running;
static volatile bool s_run;
static volatile int  s_mode = DEC_CW;
static volatile int  s_gpio = 11;
static volatile int  s_level;
static volatile bool s_adc_ok;
static uint8_t       s_wifi_prev;

static TaskHandle_t  s_task_sample;
static TaskHandle_t  s_task_decode;
static SemaphoreHandle_t s_slot_ready;
static SemaphoreHandle_t s_slot_done;
static portMUX_TYPE  s_lock = portMUX_INITIALIZER_UNLOCKED;
static volatile uint32_t s_seq;

/* settings */
static bool s_auto_wifi_off = true;
static bool s_autosave = true;
static char s_last_saved[40];

/* audio window and arena */
static int16_t *s_win[2];
static int      s_win_len;          /* samples per window */
static bool     s_win_double;
static volatile int s_win_cur;
static volatile int s_win_pos;
static volatile bool s_win_ready[2];
static volatile int  s_win_n[2];

/* text page */
static char s_text[TEXT_CAP];
static int  s_text_len;

/* SSTV (image buffer lives in PSRAM) */
static uint8_t *s_sstv_img;
static int     s_sstv_col;
static int     s_sstv_filled;

/* results */
static dsp_result_t s_results[RESULT_RING];
static int          s_result_n;
static int          s_result_head;
static int          s_sel;
static bool         s_detail;
static int          s_detail_act;

/* decoders */
static cw_t     s_cw;
static rtty_t   s_rtty;
static psk31_t  s_psk31;
static olivia_t s_olivia;
static olivia_cfg_t s_olivia_cfg;
static int16_t *s_olivia_win;
static ftx_t    s_ftx;
static bool     s_ftx_ok;
static int      s_ftx_proto = -1;
static wspr_geo_t s_wspr_geo;

/* scan-stamp helpers */
static int64_t s_slot_start_utc;    /* ms, UTC of the window that just closed */

/* ADC2 is shared with Wi-Fi, which is why Decode Settings offers "Auto Wi-Fi
   Off": the sampling task cannot read while the radio is transmitting. */
static adc_oneshot_unit_handle_t s_adc;
static adc_channel_t             s_chan;
static volatile int              s_gpio_active = -1;

static void adc_close(void)
{
    if (s_adc) {
        adc_oneshot_del_unit(s_adc);
        s_adc = NULL;
    }
    s_gpio_active = -1;
}

static bool adc_open(int gpio)
{
    adc_close();
    adc_unit_t unit;
    adc_channel_t chan;
    esp_err_t err = adc_oneshot_io_to_channel(gpio, &unit, &chan);
    if (err != ESP_OK) {
        return false;
    }
    adc_oneshot_unit_init_cfg_t ucfg = { .unit_id = unit };
    err = adc_oneshot_new_unit(&ucfg, &s_adc);
    if (err != ESP_OK) {
        s_adc = NULL;
        return false;
    }
    adc_oneshot_chan_cfg_t ccfg = {
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    err = adc_oneshot_config_channel(s_adc, chan, &ccfg);
    if (err != ESP_OK) {
        adc_close();
        return false;
    }
    s_chan = chan;
    s_gpio_active = gpio;
    return true;
}

/* ------------------------------------------------------------ settings */

void decode_opts_load(void)
{
    uint8_t v = 0;
    if (storage_load_decode_opts(&v) == ESP_OK) {
        s_auto_wifi_off = (v & 1) != 0;
        s_autosave = (v & 2) != 0;
    }
}

static void decode_opts_save(void)
{
    uint8_t v = (uint8_t)((s_auto_wifi_off ? 1 : 0) | (s_autosave ? 2 : 0));
    storage_save_decode_opts(v);
}

bool decode_auto_wifi_off(void) { return s_auto_wifi_off; }

void decode_set_auto_wifi_off(bool on)
{
    s_auto_wifi_off = on;
    decode_opts_save();
}

bool decode_autosave(void) { return s_autosave; }

void decode_set_autosave(bool on)
{
    s_autosave = on;
    decode_opts_save();
}

const char *decode_last_saved(void) { return s_last_saved; }

/* ---------------------------------------------------------------- arena */

static bool arena_alloc(void)
{
    if (s_olivia_win && s_sstv_img) {
        return true;
    }
    s_olivia_win = heap_caps_malloc(sizeof(int16_t) * DECODE_FS * 5,
                                    MALLOC_CAP_SPIRAM);
    s_sstv_img = heap_caps_malloc((size_t)SSTV_W * SSTV_H, MALLOC_CAP_SPIRAM);
    if (!s_olivia_win || !s_sstv_img) {
        ESP_LOGE("decode", "PSRAM arena allocation failed");
        return false;
    }
    return true;
}

/* Windows are taken once per geometry and kept: a 15 s slot pair for the
   FT8 family, a single 111 s window for WSPR. */
static int16_t *win_get(int samples, bool dbl, int16_t **second)
{
    static int16_t *small[2];
    static int16_t *big;
    static int small_len;
    static int big_len;
    if (samples <= 0) {
        return NULL;
    }
    if (second) {
        *second = NULL;
    }
    if (samples <= 15 * DECODE_FS) {
        if (!small[0] || small_len < samples) {
            if (small[0]) {
                heap_caps_free(small[0]);
                heap_caps_free(small[1]);
            }
            small_len = (int)(15 * DECODE_FS);
            small[0] = heap_caps_malloc(sizeof(int16_t) * (size_t)small_len,
                                        MALLOC_CAP_SPIRAM);
            small[1] = dbl ? heap_caps_malloc(sizeof(int16_t) * (size_t)small_len,
                                              MALLOC_CAP_SPIRAM) : NULL;
            if (!small[0] || (dbl && !small[1])) {
                ESP_LOGE("decode", "slot window allocation failed");
                return NULL;
            }
        }
        if (dbl && !small[1]) {
            small[1] = heap_caps_malloc(sizeof(int16_t) * (size_t)small_len,
                                        MALLOC_CAP_SPIRAM);
            if (!small[1]) {
                return NULL;
            }
        }
        if (second) {
            *second = small[1];
        }
        return small[0];
    }
    if (!big || big_len < samples) {
        if (big) {
            heap_caps_free(big);
        }
        big_len = samples + DECODE_FS;
        big = heap_caps_malloc(sizeof(int16_t) * (size_t)big_len,
                               MALLOC_CAP_SPIRAM);
        if (!big) {
            ESP_LOGE("decode", "long window allocation failed");
            return NULL;
        }
    }
    return big;
}

/* Per-mode window geometry: slot length in samples and whether the sampler
   can run ahead into a second buffer. */
static int mode_window_samples(int mode, int *period_ms, int *align_ms)
{
    *align_ms = 0;
    switch (mode) {
    case DEC_FT4:  *period_ms = 7500;   return 7500 * DECODE_FS / 1000;
    case DEC_FT8:  *period_ms = 15000;  return 15000 * DECODE_FS / 1000;
    case DEC_JS8:  *period_ms = 15000;  return 15000 * DECODE_FS / 1000;
    case DEC_WSPR: *period_ms = 120000; *align_ms = 1000;
        return (int)(8192.0f * 162.0f * DECODE_FS / 12000.0f);
    default:       *period_ms = 0;      return 0;
    }
}

static int ftx_proto_for(int mode)
{
    switch (mode) {
    case DEC_FT4: return FTX_PROTO_FT4;
    case DEC_JS8: return FTX_PROTO_JS8;
    default:      return FTX_PROTO_FT8;
    }
}

static bool ftx_prepare(int mode)
{
    static void *arena;
    static size_t arena_sz;
    int proto = ftx_proto_for(mode);
    if (s_ftx_ok && s_ftx_proto == proto && arena) {
        ftx_reset(&s_ftx);
        return true;
    }
    size_t need = ftx_need(proto, DECODE_FS);
    if (!arena || arena_sz < need) {
        void *mem = heap_caps_malloc(need, MALLOC_CAP_SPIRAM);
        if (!mem) {
            ESP_LOGE("decode", "ftx arena %u bytes failed", (unsigned)need);
            s_ftx_ok = false;
            return false;
        }
        if (arena) {
            heap_caps_free(arena);
        }
        arena = mem;
        arena_sz = need;
    }
    s_ftx_ok = ftx_init(&s_ftx, arena, arena_sz, proto, DECODE_FS);
    s_ftx_proto = s_ftx_ok ? proto : -1;
    return s_ftx_ok;
}

/* ----------------------------------------------------------------- text */

static void text_clear(void)
{
    portENTER_CRITICAL(&s_lock);
    s_text[0] = '\0';
    s_text_len = 0;
    s_seq++;
    portEXIT_CRITICAL(&s_lock);
}

static void text_put(void *ctx, char c)
{
    (void)ctx;
    if (c < 0x20 && c != 0) {
        return;
    }
    portENTER_CRITICAL(&s_lock);
    if (s_text_len >= TEXT_CAP - 1) {
        int drop = TEXT_CAP / 4;
        memmove(s_text, s_text + drop, (size_t)(s_text_len - drop));
        s_text_len -= drop;
    }
    s_text[s_text_len++] = c;
    s_text[s_text_len] = '\0';
    s_seq++;
    portEXIT_CRITICAL(&s_lock);
}

/* ----------------------------------------------------------------- SSTV */

static void sstv_push(const int16_t *block, int n)
{
    int lo = 32767;
    int hi = -1;
    for (int i = 0; i < n; ++i) {
        if (block[i] < lo) { lo = block[i]; }
        if (block[i] > hi) { hi = block[i]; }
    }
    int span = hi - lo;
    if (span < 8) {
        span = 8;
    }
    if (s_sstv_col >= SSTV_W) {
        for (int y = 0; y < SSTV_H; ++y) {
            memmove(s_sstv_img + y * SSTV_W, s_sstv_img + y * SSTV_W + 1,
                    SSTV_W - 1);
        }
        s_sstv_col = SSTV_W - 1;
    }
    for (int y = 0; y < SSTV_H; ++y) {
        int i = y * n / SSTV_H;
        int v = (block[i] - lo) * 255 / span;
        if (v < 0) { v = 0; }
        if (v > 255) { v = 255; }
        s_sstv_img[y * SSTV_W + s_sstv_col] = (uint8_t)v;
    }
    s_sstv_col++;
    if (s_sstv_col > s_sstv_filled) {
        s_sstv_filled = s_sstv_col;
    }
    s_seq++;
}

/* -------------------------------------------------------------- results */

static void utc_of(int64_t ms, dsp_result_t *r)
{
    if (ms < 1600000000000LL) {
        return;
    }
    time_t t = (time_t)(ms / 1000);
    struct tm tm;
    gmtime_r(&t, &tm);
    r->year = (int16_t)(tm.tm_year + 1900);
    r->mon = (uint8_t)(tm.tm_mon + 1);
    r->day = (uint8_t)tm.tm_mday;
    r->hour = (uint8_t)tm.tm_hour;
    r->min = (uint8_t)tm.tm_min;
    r->sec = (uint8_t)tm.tm_sec;
}

static void result_add(const dsp_result_t *r)
{
    portENTER_CRITICAL(&s_lock);
    s_results[s_result_head] = *r;
    s_result_head = (s_result_head + 1) % RESULT_RING;
    if (s_result_n < RESULT_RING) {
        s_result_n++;
    }
    s_seq++;
    portEXIT_CRITICAL(&s_lock);
}

static void results_clear(void)
{
    portENTER_CRITICAL(&s_lock);
    s_result_n = 0;
    s_result_head = 0;
    s_sel = 0;
    s_detail = false;
    s_seq++;
    portEXIT_CRITICAL(&s_lock);
}

/* ------------------------------------------------------------ decoders */

static void pipeline_reset(int mode)
{
    s_text_len = 0;
    s_text[0] = '\0';
    s_level = 0;
    s_sstv_col = 0;
    s_sstv_filled = 0;
    if (s_sstv_img) {
        memset(s_sstv_img, 0, SSTV_W * SSTV_H);
    }

    cw_reset(&s_cw);
    rtty_reset(&s_rtty);
    psk31_reset(&s_psk31);
    olivia_reset(&s_olivia, &s_olivia_cfg);
    results_clear();

    if (mode == DEC_FT8 || mode == DEC_FT4 || mode == DEC_JS8) {
        ftx_prepare(mode);
    }
    if (mode == DEC_WSPR) {
        wspr_geo(&s_wspr_geo, DECODE_FS);
    }
    s_win_pos = 0;
    s_win_cur = 0;
    s_win_ready[0] = s_win_ready[1] = false;
}

static void text_mode_feed(int mode, const int16_t *s, int n)
{
    static int last_level = -1;
    static int level_tick;
    switch (mode) {
    case DEC_CW:
        cw_feed(&s_cw, s, n, text_put, NULL);
        s_level = s_cw.level;
        break;
    case DEC_RTTY:
        rtty_feed(&s_rtty, s, n, text_put, NULL);
        s_level = s_rtty.level;
        break;
    case DEC_PSK31:
        psk31_feed(&s_psk31, s, n, text_put, NULL);
        s_level = s_psk31.level;
        break;
    case DEC_OLIVIA:
        olivia_feed(&s_olivia, s, n, text_put, NULL);
        s_level = 40;
        break;
    default:
        break;
    }
    if (s_level != last_level && ++level_tick >= 8) {
        last_level = s_level;
        level_tick = 0;
        s_seq++;
    }
}

static void run_slot_decode(int mode, const int16_t *win, int n, int64_t slot_utc)
{
    dsp_result_t res[24];
    int got = 0;
    int period_ms = 0, align_ms = 0;
    mode_window_samples(mode, &period_ms, &align_ms);
    (void)align_ms;

    if (mode == DEC_WSPR) {
        wspr_geo_t geo;
        wspr_geo(&geo, DECODE_FS);
        got = wspr_decode(&geo, win, res);
    } else if (ftx_prepare(mode)) {
        ftx_feed(&s_ftx, win, n);
        if (mode == DEC_JS8) {
            got = js8_decode(&s_ftx.wf, res, 24);
        } else {
            got = ftx_decode(&s_ftx, res, 24);
        }
    }
    for (int i = 0; i < got; ++i) {
        utc_of(slot_utc, &res[i]);
        if (!res[i].call[0] && res[i].msg[0]) {
            snprintf(res[i].call, sizeof(res[i].call), "%s", res[i].msg);
        }
        result_add(&res[i]);
    }
    if (got) {
        s_seq++;
    }
}

/* ---------------------------------------------------------------- tasks */

static bool adc_read_block(int16_t *out, int n)
{
    int64_t next = esp_timer_get_time();
    for (int i = 0; i < n; ++i) {
        int raw = 0;
        if (!s_adc || adc_oneshot_read(s_adc, s_chan, &raw) != ESP_OK) {
            return false;
        }
        out[i] = (int16_t)(raw - 2048);
        next += 1000000 / DECODE_FS;
        int64_t now = esp_timer_get_time();
        if (next > now) {
            esp_rom_delay_us((uint32_t)(next - now));
        } else {
            next = now;
        }
    }
    return true;
}

static void decode_task(void *arg)
{
    (void)arg;
    static int16_t buf[DECODE_BLOCK * 4];
    for (;;) {
        if (xSemaphoreTake(s_slot_ready, pdMS_TO_TICKS(200)) != pdTRUE) {
            if (!s_run) {
                break;
            }
            continue;
        }
        if (!s_run) {
            break;
        }
        int idx = s_win_cur ^ 1;
        if (!s_win_double) {
            idx = 0;
        }
        if (s_win_ready[idx]) {
            int mode;
            portENTER_CRITICAL(&s_lock);
            mode = s_mode;
            portEXIT_CRITICAL(&s_lock);
            int64_t slot_utc = s_slot_start_utc;
            run_slot_decode(mode, s_win[idx], s_win_n[idx], slot_utc);
            s_win_ready[idx] = false;
        }
        if (!s_win_double) {
            xSemaphoreGive(s_slot_done);
        }
    }
    s_task_decode = NULL;
    vTaskDelete(NULL);
    (void)buf;
}

static void sample_task(void *arg)
{
    (void)arg;
    static int16_t block[DECODE_BLOCK];
    int period_ms = 0, align_ms = 0;
    int win_samples = 0;
    int64_t skip = 0;

    for (;;) {
        if (!s_run) {
            break;
        }
        int mode;
        portENTER_CRITICAL(&s_lock);
        mode = s_mode;
        portEXIT_CRITICAL(&s_lock);

        win_samples = mode_window_samples(mode, &period_ms, &align_ms);
        s_win_double = (win_samples > 0 && win_samples <= 15 * DECODE_FS);
        if (win_samples > 0 && !s_win[0]) {
            int16_t *second = NULL;
            int16_t *w = win_get(win_samples, s_win_double, &second);
            if (!w) {
                vTaskDelay(pdMS_TO_TICKS(50));
                continue;
            }
            s_win[0] = w;
            s_win[1] = second;
            s_win_len = win_samples;
        }
        if (s_gpio != s_gpio_active && !adc_open(s_gpio)) {
            s_adc_ok = false;
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }
        if (!adc_read_block(block, DECODE_BLOCK)) {
            static bool logged;
            if (!logged) { logged = true; ESP_LOGE("decode", "adc read failed"); }
            s_adc_ok = false;
            s_level = 0;
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        s_adc_ok = true;

        if (win_samples <= 0) {
            text_mode_feed(mode, block, DECODE_BLOCK);
            if (mode == DEC_SSTV) {
                sstv_push(block, DECODE_BLOCK);
            }
            continue;
        }

        /* slot modes: fill the window, hand it to the decode task */
        int consumed = 0;
        while (consumed < DECODE_BLOCK) {
            if (skip > 0) {
                int drop = (skip < DECODE_BLOCK - consumed) ? (int)skip
                                                            : DECODE_BLOCK - consumed;
                skip -= drop;
                consumed += drop;
                continue;
            }
            int idx = s_win_double ? s_win_cur : 0;
            int take = win_samples - s_win_pos;
            if (take > DECODE_BLOCK - consumed) {
                take = DECODE_BLOCK - consumed;
            }
            memcpy(s_win[idx] + s_win_pos, block + consumed,
                   sizeof(int16_t) * (size_t)take);
            s_win_pos += take;
            consumed += take;
            if (s_win_pos < win_samples) {
                continue;
            }
            s_win_pos = 0;
            s_win_n[idx] = win_samples;
            s_win_ready[idx] = true;
            s_slot_start_utc = clock_utc_now() - (int64_t)win_samples * 1000 / DECODE_FS;
            if (s_win_double) {
                s_win_cur ^= 1;
                xSemaphoreGive(s_slot_ready);
            } else {
                xSemaphoreGive(s_slot_ready);
                xSemaphoreTake(s_slot_done, portMAX_DELAY);
            }
            if (period_ms > 0) {
                int64_t utc = clock_utc_now();
                if (utc > 1600000000000LL) {
                    int64_t rem = (utc - align_ms) % period_ms;
                    if (rem < 0) {
                        rem += period_ms;
                    }
                    skip = (period_ms - rem) * DECODE_FS / 1000;
                    if (skip > (int64_t)win_samples / 2) {
                        skip = 0;
                    }
                }
            }
        }
    }
    s_task_sample = NULL;
    vTaskDelete(NULL);
}

/* ------------------------------------------------------------- start/stop */

void decode_start(void)
{
    if (s_running) {
        return;
    }
    if (!arena_alloc()) {
        return;
    }
    s_wifi_prev = s_wifi_mode;
    if (s_auto_wifi_off && s_wifi_prev != 0) {
        wifi_off();
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    cw_init(&s_cw, DECODE_FS);
    rtty_init(&s_rtty, DECODE_FS);
    psk31_init(&s_psk31, DECODE_FS);
    olivia_cfg(&s_olivia_cfg, 8, 250, DECODE_FS);
    olivia_init(&s_olivia, &s_olivia_cfg, DECODE_FS, s_olivia_win,
                DECODE_FS * 4);
    wspr_geo(&s_wspr_geo, DECODE_FS);

    if (!adc_open(s_gpio)) {
        ESP_LOGE("decode", "ADC GPIO %d unavailable", s_gpio);
    }
    if (!s_slot_ready) {
        s_slot_ready = xSemaphoreCreateBinary();
        s_slot_done = xSemaphoreCreateBinary();
    }
    pipeline_reset(s_mode);
    s_run = true;
    s_running = true;
    s_seq++;
    BaseType_t tr = xTaskCreatePinnedToCore(decode_task, "decode_dsp", 12288,
                                            NULL, 4, &s_task_decode, 1);
    BaseType_t sr = xTaskCreate(sample_task, "decode_adc", 4096, NULL, 12, &s_task_sample);
    ESP_LOGI("decode", "tasks dsp=%d adc=%d gpio=%d adc_ok=%d", (int)tr, (int)sr, s_gpio, (int)(s_adc != NULL));
}

void decode_stop(void)
{
    if (!s_running) {
        return;
    }
    s_run = false;
    xSemaphoreGive(s_slot_ready);
    if (s_autosave) {
        decode_save_now();
    }
    for (int i = 0; i < 200 && (s_task_sample || s_task_decode); ++i) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    s_running = false;
    adc_close();
    if (s_auto_wifi_off) {
        if (s_wifi_prev == 1) {
            wifi_start_ap();
        } else if (s_wifi_prev == 2) {
            wifi_sta_connect();
        }
    }
    s_wifi_prev = 0;
}

bool decode_poll(uint32_t now)
{
    (void)now;
    static uint32_t seen;
    if (!s_running) {
        return false;
    }
    uint32_t seq;
    portENTER_CRITICAL(&s_lock);
    seq = s_seq;
    portEXIT_CRITICAL(&s_lock);
    if (seq == seen) {
        return false;
    }
    seen = seq;
    return true;
}

/* ------------------------------------------------------------------ mode */

void decode_set_gpio(int pin)
{
    if (pin < 0 || pin > 48) {
        return;
    }
    s_gpio = pin;
}

void decode_set_mode(int idx)
{
    if (idx < 0 || idx >= DECODE_MODE_COUNT) {
        idx = DECODE_MODE_CW;
    }
    portENTER_CRITICAL(&s_lock);
    s_mode = idx;
    portEXIT_CRITICAL(&s_lock);
    if (s_running) {
        pipeline_reset(idx);
    }
}

void decode_cycle_mode(void)
{
    decode_set_mode((s_mode + 1) % DECODE_MODE_COUNT);
}

void decode_cycle_gpio(int dir)
{
    int step = dir >= 0 ? 1 : 3;
    s_gpio = 11 + ((s_gpio - 11 + step) & 3);
    if (s_running) {
        pipeline_reset(s_mode);
    }
}

bool decode_running(void) { return s_running; }

const char *decode_mode_str(void)
{
    int m = s_mode;
    if (m < 0 || m >= DECODE_MODE_COUNT) {
        m = 0;
    }
    return s_mode_names[m];
}

int decode_gpio(void) { return s_gpio; }
int decode_level(void) { return s_level; }

/* 슬롯 모드 진행률/남은 시간 (FT8/FT4/JS8/WSPR) */
int decode_slot_progress(void)
{
    if (!s_running || s_win_len <= 0) {
        return 0;
    }
    int p = s_win_pos * 100 / s_win_len;
    return p < 0 ? 0 : (p > 100 ? 100 : p);
}

int decode_slot_left_ms(void)
{
    if (!s_running || s_win_len <= 0) {
        return 0;
    }
    int left = s_win_len - s_win_pos;
    if (left < 0) {
        left = 0;
    }
    return left * 1000 / DECODE_FS;
}

int decode_mode_period_ms(void)
{
    int pm = 0, am = 0;
    mode_window_samples(s_mode, &pm, &am);
    return pm;
}

int decode_mode(void) { return s_mode; }

/* 모드별 대표 호출 주파수 (HF, USB/LSB). */
uint32_t decode_mode_qrg(int mode)
{
    switch (mode) {
    case DECODE_MODE_CW:     return 7030000u;   /* 40m CW */
    case DECODE_MODE_RTTY:   return 14083000u;  /* 20m RTTY */
    case DECODE_MODE_PSK31:  return 14070000u;  /* 20m PSK */
    case DECODE_MODE_SSTV:   return 14230000u;  /* 20m SSTV */
    case DECODE_MODE_FT8:    return 14074000u;  /* 20m FT8 */
    case DECODE_MODE_FT4:    return 7047500u;   /* 40m FT4 */
    case DECODE_MODE_WSPR:   return 14095600u;  /* 20m WSPR */
    case DECODE_MODE_JS8:    return 14078000u;  /* 20m JS8 */
    case DECODE_MODE_OLIVIA: return 14071500u;  /* 20m Olivia */
    default:                 return 14074000u;
    }
}

const char *decode_text(void) { return s_text; }

int decode_text_lines(void)
{
    int lines = 1;
    for (int i = 0; i < s_text_len; ++i) {
        if (s_text[i] == '\n') {
            lines++;
        }
    }
    return lines;
}

void decode_text_line(int idx, char *out, int cap)
{
    if (cap <= 0) {
        return;
    }
    out[0] = '\0';
    int line = 0;
    int start = 0;
    for (int i = 0; i <= s_text_len; ++i) {
        if (i == s_text_len || s_text[i] == '\n') {
            if (line == idx) {
                int n = i - start;
                if (n > cap - 1) {
                    n = cap - 1;
                }
                memcpy(out, s_text + start, (size_t)n);
                out[n] = '\0';
                return;
            }
            line++;
            start = i + 1;
        }
    }
}

const uint8_t *decode_image(int *w, int *h, int *filled)
{
    if (w) { *w = SSTV_W; }
    if (h) { *h = SSTV_H; }
    if (filled) { *filled = s_sstv_filled; }
    return s_sstv_img ? s_sstv_img : NULL;
}

/* --------------------------------------------------------------- results */

bool decode_mode_is_list(void)
{
    int m = s_mode;
    return m == DEC_FT8 || m == DEC_FT4 || m == DEC_WSPR || m == DEC_JS8;
}

int decode_result_count(void)
{
    return s_result_n;
}

bool decode_result_get(int idx, dsp_result_t *out)
{
    if (idx < 0 || idx >= s_result_n) {
        return false;
    }
    portENTER_CRITICAL(&s_lock);
    int pos = (s_result_head - 1 - idx + RESULT_RING * 2) % RESULT_RING;
    *out = s_results[pos];
    portEXIT_CRITICAL(&s_lock);
    return true;
}

int decode_result_selected(void) { return s_sel; }

void decode_result_select(int idx)
{
    if (idx < 0) { idx = 0; }
    if (idx >= s_result_n) { idx = s_result_n ? s_result_n - 1 : 0; }
    s_sel = idx;
    s_seq++;
}

void decode_result_move(int dir)
{
    if (s_result_n <= 0) {
        return;
    }
    int next = s_sel + dir;
    if (next < 0) { next = 0; }
    if (next >= s_result_n) { next = s_result_n - 1; }
    s_sel = next;
    s_seq++;
}

bool decode_detail_open(void) { return s_detail; }

void decode_open_detail(void)
{
    if (s_result_n <= 0) {
        return;
    }
    s_detail = true;
    s_detail_act = 0;
    s_seq++;
}

void decode_detail_close(void)
{
    s_detail = false;
    s_detail_act = 0;
    s_seq++;
}

int decode_detail_action(void) { return s_detail_act; }

void decode_detail_move(int dir)
{
    s_detail_act = (s_detail_act + dir + 3) % 3;
    s_seq++;
}

/* ---------------------------------------------------- distance / bearing */

bool decode_grid_distance(const char *grid, int *km, int *bearing)
{
    if (!grid || strlen(grid) < 4) {
        return false;
    }
    for (int i = 0; i < 4; ++i) {
        if (i < 2) {
            if (grid[i] < 'A' || grid[i] > 'R') { return false; }
        } else if (grid[i] < '0' || grid[i] > '9') {
            return false;
        }
    }
    /* my place: the weather app's coordinates (Settings > Weather place) */
    float lat1 = weather_lat();
    float lon1 = weather_lon();
    float lon2 = -180.0f + 20.0f * (float)(grid[0] - 'A') + 2.0f * (float)(grid[2] - '0') + 1.0f;
    float lat2 = -90.0f + 10.0f * (float)(grid[1] - 'A') + (float)(grid[3] - '0') + 0.5f;

    const float d2r = 3.14159265f / 180.0f;
    float dlat = (lat2 - lat1) * d2r;
    float dlon = (lon2 - lon1) * d2r;
    float a = sinf(dlat / 2) * sinf(dlat / 2) +
              cosf(lat1 * d2r) * cosf(lat2 * d2r) * sinf(dlon / 2) * sinf(dlon / 2);
    float c = 2.0f * atan2f(sqrtf(a), sqrtf(1.0f - a));
    if (km) {
        *km = (int)(6371.0f * c + 0.5f);
    }
    if (bearing) {
        float y = sinf(dlon) * cosf(lat2 * d2r);
        float x = cosf(lat1 * d2r) * sinf(lat2 * d2r) -
                  sinf(lat1 * d2r) * cosf(lat2 * d2r) * cosf(dlon);
        float b = atan2f(y, x) / d2r;
        if (b < 0) { b += 360.0f; }
        *bearing = (int)(b + 0.5f) % 360;
    }
    return true;
}

/* ------------------------------------------------------------------ save */

static void save_stamp(char *out, size_t n)
{
    int y = 0, mo = 0, d = 0, h = 0, mi = 0;
    local_datetime(&y, &mo, &d, &h, &mi);
    if (y < 2020) {
        snprintf(out, n, "uptime-%lu", (unsigned long)(now_ms() / 1000));
        return;
    }
    snprintf(out, n, "%04d%02d%02d-%02d%02d%02d", y, mo, d, h, mi,
             (int)((now_ms() / 1000) % 60));
}

static uint32_t crc_calc(const uint8_t *p, size_t n)
{
    return flashfs_crc(p, n);
}

static uint32_t adler32_calc(const uint8_t *p, size_t n)
{
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < n; ++i) {
        a = (a + p[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

static size_t put_chunk(uint8_t *out, const char *type, const uint8_t *data,
                        size_t len)
{
    size_t o = 0;
    uint32_t l = (uint32_t)len;
    out[o++] = (uint8_t)(l >> 24);
    out[o++] = (uint8_t)(l >> 16);
    out[o++] = (uint8_t)(l >> 8);
    out[o++] = (uint8_t)l;
    memcpy(out + o, type, 4);
    o += 4;
    if (len) {
        memcpy(out + o, data, len);
        o += len;
    }
    uint32_t c = crc_calc(out + 4, o - 4);
    out[o++] = (uint8_t)(c >> 24);
    out[o++] = (uint8_t)(c >> 16);
    out[o++] = (uint8_t)(c >> 8);
    out[o++] = (uint8_t)c;
    return o;
}

/* 8-bit greyscale PNG with stored zlib blocks. */
static bool save_sstv_png(const char *name)
{
    const int w = SSTV_W;
    const int h = SSTV_H;
    size_t raw_sz = (size_t)h * (size_t)(w + 1);
    size_t cap = raw_sz * 3 + 4096;
    uint8_t *buf = (uint8_t *)heap_caps_malloc(cap, MALLOC_CAP_SPIRAM);
    if (!buf) {
        return false;
    }
    uint8_t *raw = buf;
    for (int y = 0; y < h; ++y) {
        raw[y * (w + 1)] = 0;
        memcpy(raw + y * (w + 1) + 1, s_sstv_img + y * w, (size_t)w);
    }
    uint8_t *z = buf + raw_sz;
    const size_t zcap = cap - raw_sz;
    size_t zo = 0;
    z[zo++] = 0x78;
    z[zo++] = 0x01;
    size_t off = 0;
    while (off < raw_sz) {
        size_t blk = raw_sz - off;
        if (blk > 65535) {
            blk = 65535;
        }
        bool last = (off + blk >= raw_sz);
        if (zo + 5 + blk + 4 > zcap) {
            heap_caps_free(buf);
            return false;
        }
        z[zo++] = last ? 1 : 0;
        z[zo++] = (uint8_t)blk;
        z[zo++] = (uint8_t)(blk >> 8);
        z[zo++] = (uint8_t)~blk;
        z[zo++] = (uint8_t)(~blk >> 8);
        memcpy(z + zo, raw + off, blk);
        zo += blk;
        off += blk;
    }
    uint32_t ad = adler32_calc(raw, raw_sz);
    z[zo++] = (uint8_t)(ad >> 24);
    z[zo++] = (uint8_t)(ad >> 16);
    z[zo++] = (uint8_t)(ad >> 8);
    z[zo++] = (uint8_t)ad;

    uint8_t *png = z + zo;
    uint8_t *p = png;
    const size_t png_cap = cap - raw_sz - zo;
    if (png_cap < 8 + 25 + 12 + zo + 12) {
        heap_caps_free(buf);
        return false;
    }
    static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    memcpy(p, sig, 8);
    p += 8;
    uint8_t ihdr[13] = {0};
    ihdr[0] = (uint8_t)(w >> 24);
    ihdr[1] = (uint8_t)(w >> 16);
    ihdr[2] = (uint8_t)(w >> 8);
    ihdr[3] = (uint8_t)w;
    ihdr[4] = (uint8_t)(h >> 24);
    ihdr[5] = (uint8_t)(h >> 16);
    ihdr[6] = (uint8_t)(h >> 8);
    ihdr[7] = (uint8_t)h;
    ihdr[8] = 8;
    ihdr[9] = 0;
    p += put_chunk(p, "IHDR", ihdr, sizeof(ihdr));
    p += put_chunk(p, "IDAT", z, zo);
    p += put_chunk(p, "IEND", NULL, 0);
    size_t total = (size_t)(p - png);

    bool ok = flashfs_write_file(name, (const char *)png, total, false);
    heap_caps_free(buf);
    return ok;
}

static bool save_results_text(const char *name)
{
    char *body = (char *)heap_caps_malloc(8192, MALLOC_CAP_SPIRAM);
    if (!body) {
        return false;
    }
    int o = snprintf(body, 8192, "miniradio decode %s\n\n", decode_mode_str());
    for (int i = 0; i < s_result_n && o < 7900; ++i) {
        dsp_result_t r;
        if (!decode_result_get(i, &r)) {
            break;
        }
        o += snprintf(body + o, (size_t)(8192 - o),
                      "%02d:%02d:%02d  %-10s %-6s %+4d dB  dt %+5d ms  %+5d Hz  %s\n",
                      r.hour, r.min, r.sec, r.call, r.grid, r.snr, r.dt_ms,
                      r.df_hz, r.msg);
    }
    bool ok = flashfs_write_file(name, body, (size_t)o, false);
    heap_caps_free(body);
    return ok;
}

bool decode_save_now(void)
{
    if (!flashfs_ready()) {
        return false;
    }
    flashfs_mkdir("decode");
    char stamp[32];
    char path[64];
    save_stamp(stamp, sizeof(stamp));

    if (s_mode == DEC_SSTV) {
        if (s_sstv_filled <= 0) {
            return false;
        }
        snprintf(path, sizeof(path), "decode/sstv-%s.png", stamp);
        if (!save_sstv_png(path)) {
            return false;
        }
    } else if (decode_mode_is_list()) {
        if (s_result_n <= 0) {
            return false;
        }
        const char *tag = (s_mode == DEC_FT8) ? "ft8"
                        : (s_mode == DEC_FT4) ? "ft4"
                        : (s_mode == DEC_WSPR) ? "wspr" : "js8";
        snprintf(path, sizeof(path), "decode/%s-%s.txt", tag, stamp);
        if (!save_results_text(path)) {
            return false;
        }
    } else {
        if (s_text_len <= 0) {
            return false;
        }
        const char *tag = (s_mode == DEC_CW) ? "cw"
                        : (s_mode == DEC_RTTY) ? "rtty"
                        : (s_mode == DEC_PSK31) ? "psk31" : "olivia";
        snprintf(path, sizeof(path), "decode/%s-%s.txt", tag, stamp);
        int hl = snprintf(NULL, 0, "miniradio decode %s  GPIO %d\n\n",
                          decode_mode_str(), s_gpio);
        char *body = (char *)heap_caps_malloc((size_t)hl + (size_t)s_text_len + 2,
                                              MALLOC_CAP_SPIRAM);
        if (!body) {
            return false;
        }
        snprintf(body, (size_t)hl + 1, "miniradio decode %s  GPIO %d\n\n",
                 decode_mode_str(), s_gpio);
        memcpy(body + hl, s_text, (size_t)s_text_len);
        body[hl + s_text_len] = '\n';
        bool ok = flashfs_write_file(path, body, (size_t)(hl + s_text_len + 1),
                                     false);
        heap_caps_free(body);
        if (!ok) {
            return false;
        }
    }
    const char *base = strrchr(path, '/');
    snprintf(s_last_saved, sizeof(s_last_saved), "%s", base ? base + 1 : path);
    return true;
}

/* detail screen actions */
bool decode_detail_do(void)
{
    dsp_result_t r;
    if (s_detail_act == 0) {
        if (!flashfs_ready()) {
            return true;
        }
        flashfs_mkdir("decode");
        char stamp[32];
        char path[64];
        save_stamp(stamp, sizeof(stamp));
        const char *tag = (s_mode == DEC_FT8) ? "ft8"
                        : (s_mode == DEC_FT4) ? "ft4"
                        : (s_mode == DEC_WSPR) ? "wspr" : "js8";
        snprintf(path, sizeof(path), "decode/%s-%s.txt", tag, stamp);
        if (!decode_result_get(s_sel, &r)) {
            return true;
        }
        char body[256];
        int n = snprintf(body, sizeof(body),
                         "miniradio decode %s  %04d-%02d-%02d %02d:%02d:%02d UTC\n\n"
                         "%-10s %-6s %+4d dB  dt %+5d ms  %+5d Hz\n%s\n%s\n",
                         decode_mode_str(), r.year, r.mon, r.day, r.hour, r.min,
                         r.sec, r.call, r.grid, r.snr, r.dt_ms, r.df_hz,
                         r.msg, r.info);
        if (flashfs_write_file(path, body, (size_t)n, false)) {
            const char *base = strrchr(path, '/');
            snprintf(s_last_saved, sizeof(s_last_saved), "%s", base ? base + 1 : path);
        }
        s_detail_act = 2;
        s_seq++;
        return true;
    }
    if (s_detail_act == 1) {
        if (s_last_saved[0] && flashfs_ready()) {
            char path[64];
            snprintf(path, sizeof(path), "decode/%s", s_last_saved);
            flashfs_remove(path);
            s_last_saved[0] = '\0';
        }
        s_detail_act = 2;
        s_seq++;
        return true;
    }
    s_detail = false;
    s_detail_act = 0;
    s_seq++;
    return false;
}
