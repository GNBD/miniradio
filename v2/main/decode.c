/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * CW / RTTY audio decoder using an ADC input (ADC2, GPIO 11..14).
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_log.h"
#include "esp_err.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "esp_wifi.h"

#include "app.h"
#include "decode.h"
#include "flashfs.h"
#include "storage.h"
#include "esp_heap_caps.h"

#define DECODE_FS        8000
#define DECODE_BLOCK     176
#define DECODE_BLOCK_MS  22
#define DECODE_PI        3.14159265f

typedef enum {
    DECODE_MODE_CW = 0,
    DECODE_MODE_RTTY,
    DECODE_MODE_FT4,
    DECODE_MODE_FT8,
    DECODE_MODE_SSTV,
} decode_mode_t;

static decode_mode_t s_mode = DECODE_MODE_CW;
static int      s_gpio = 11;
static bool     s_running;
static bool     s_adc_ok;
static uint8_t  s_wifi_prev;

static adc_oneshot_unit_handle_t s_adc;
static adc_channel_t             s_chan;
static int16_t                   s_block[DECODE_BLOCK];

static char s_text[256];
static int  s_text_len;
static int  s_level;
static bool s_changed;

/* ---- Decode Settings ---- */
static bool s_auto_wifi_off = true;
static bool s_autosave = true;
static char s_last_saved[40];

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

bool decode_auto_wifi_off(void)
{
    return s_auto_wifi_off;
}

void decode_set_auto_wifi_off(bool on)
{
    s_auto_wifi_off = on;
    decode_opts_save();
}

bool decode_autosave(void)
{
    return s_autosave;
}

void decode_set_autosave(bool on)
{
    s_autosave = on;
    decode_opts_save();
}

const char *decode_last_saved(void)
{
    return s_last_saved;
}

static bool s_cw_key;
static int  s_cw_mark_ms;
static int  s_cw_gap_ms;
static bool s_cw_letter_done;
static bool s_cw_word_done;
static char s_cw_char[10];
static int  s_cw_char_len;
static float s_cw_noise;

static int  s_rtty_state;
static int  s_rtty_bitcount;
static uint8_t s_rtty_data;
static bool s_rtty_figs;

/* SSTV: 최근 수신 엔벨로프를 열 단위로 쌓아 둔다 (실제 ADC 값) */
#define SSTV_W 152
#define SSTV_H 40
static uint8_t s_sstv_img[SSTV_H][SSTV_W];
static int     s_sstv_col;
static int     s_sstv_filled;

static const struct {
    const char *code;
    char ch;
} s_morse[] = {
    {".-", 'A'}, {"-...", 'B'}, {"-.-.", 'C'}, {"-..", 'D'},
    {".", 'E'}, {"..-.", 'F'}, {"--.", 'G'}, {"....", 'H'},
    {"..", 'I'}, {".---", 'J'}, {"-.-", 'K'}, {".-..", 'L'},
    {"--", 'M'}, {"-.", 'N'}, {"---", 'O'}, {".--.", 'P'},
    {"--.-", 'Q'}, {".-.", 'R'}, {"...", 'S'}, {"-", 'T'},
    {"..-", 'U'}, {"...-", 'V'}, {".--", 'W'}, {"-..-", 'X'},
    {"-.--", 'Y'}, {"--..", 'Z'}, {"-----", '0'}, {".----", '1'},
    {"..---", '2'}, {"...--", '3'}, {"....-", '4'}, {".....", '5'},
    {"-....", '6'}, {"--...", '7'}, {"---..", '8'}, {"----.", '9'},
    {".-.-.-", '.'}, {"--..--", ','}, {"..--..", '?'}, {"-.-.--", '!'},
    {"-..-.", '/'}, {"-....-", '-'}, {"-.--.", '('}, {"-.--.-", ')'},
    {"---...", ':'}, {"-.-.-.", ';'}, {"-...-", '='}, {".-.-.", '+'},
};

static const char s_baudot_letters[32] = {
    '\0', 'E', '\n', 'A', ' ', 'S', 'I', 'U', '\r', 'D', 'R', 'J',
    'N', 'F', 'C', 'K', 'T', 'Z', 'L', 'W', 'H', 'Y', 'P', 'Q',
    'O', 'B', 'G', 0x01, 'M', 'X', 'V', 0x02,
};

static const char s_baudot_figs[32] = {
    '\0', '3', '\n', '-', ' ', '\'', '8', '7', '\r', '$', '4', '\a',
    ',', '!', ':', '(', '5', '"', ')', '2', '#', '6', '0', '1',
    '9', '?', '&', 0x01, '.', '/', ';', 0x02,
};

static void sstv_push(const int16_t *block)
{
    int lo = 32767;
    int hi = -1;
    for (int i = 0; i < DECODE_BLOCK; ++i) {
        int v = block[i];
        if (v < lo) { lo = v; }
        if (v > hi) { hi = v; }
    }
    int span = hi - lo;
    if (span < 8) {
        span = 8;
    }
    if (s_sstv_col >= SSTV_W) {
        for (int y = 0; y < SSTV_H; ++y) {
            memmove(&s_sstv_img[y][0], &s_sstv_img[y][1], SSTV_W - 1);
        }
        s_sstv_col = SSTV_W - 1;
    }
    for (int y = 0; y < SSTV_H; ++y) {
        int i = y * DECODE_BLOCK / SSTV_H;
        int v = (block[i] - lo) * 255 / span;
        if (v < 0) { v = 0; }
        if (v > 255) { v = 255; }
        s_sstv_img[y][s_sstv_col] = (uint8_t)v;
    }
    s_sstv_col++;
    if (s_sstv_col > s_sstv_filled) {
        s_sstv_filled = s_sstv_col;
    }
    s_changed = true;
}

static void text_clear(void)
{
    s_text[0] = '\0';
    s_text_len = 0;
    s_changed = true;
}

static void text_put(char c)
{
    if (c == '\0' || c == '\r') {
        return;
    }
    if (c == '\n') {
        c = ' ';
    }
    if (s_text_len >= (int)sizeof(s_text) - 1) {
        memmove(s_text, s_text + 128, (size_t)(s_text_len - 128));
        s_text_len -= 128;
    }
    s_text[s_text_len++] = c;
    s_text[s_text_len] = '\0';
    s_changed = true;
}

static void adc_close(void)
{
    if (s_adc) {
        adc_oneshot_del_unit(s_adc);
        s_adc = NULL;
    }
    s_adc_ok = false;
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
    adc_oneshot_unit_init_cfg_t ucfg = {
        .unit_id = unit,
    };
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
    s_adc_ok = true;
    return true;
}

static bool adc_read_block(void)
{
    if (!s_adc || !s_adc_ok) {
        return false;
    }
    int64_t next = esp_timer_get_time();
    for (int i = 0; i < DECODE_BLOCK; ++i) {
        int raw = 0;
        if (adc_oneshot_read(s_adc, s_chan, &raw) != ESP_OK) {
            return false;
        }
        s_block[i] = (int16_t)(raw - 2048);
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

static float tone_mag(float freq)
{
    float w = 2.0f * DECODE_PI * freq / DECODE_FS;
    float c = 2.0f * cosf(w);
    float s0 = 0.0f, s1 = 0.0f, s2 = 0.0f;
    for (int i = 0; i < DECODE_BLOCK; ++i) {
        s0 = (float)s_block[i] + c * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    float p = s1 * s1 + s2 * s2 - c * s1 * s2;
    if (p < 0.0f) {
        p = 0.0f;
    }
    return sqrtf(p) / DECODE_BLOCK;
}

static char morse_char(const char *code)
{
    for (size_t i = 0; i < sizeof(s_morse) / sizeof(s_morse[0]); ++i) {
        if (strcmp(code, s_morse[i].code) == 0) {
            return s_morse[i].ch;
        }
    }
    return '?';
}

static void cw_finish_char(void)
{
    if (s_cw_char_len == 0) {
        return;
    }
    s_cw_char[s_cw_char_len] = '\0';
    text_put(morse_char(s_cw_char));
    s_cw_char_len = 0;
}

static void cw_reset(void)
{
    s_cw_key = false;
    s_cw_mark_ms = 0;
    s_cw_gap_ms = 0;
    s_cw_letter_done = false;
    s_cw_word_done = false;
    s_cw_char_len = 0;
    s_cw_noise = 10.0f;
}

static void cw_process(void)
{
    float mag = 0.0f;
    for (int f = 500; f <= 900; f += 100) {
        float m = tone_mag((float)f);
        if (m > mag) {
            mag = m;
        }
    }
    int lvl = (int)(mag * 0.4f);
    if (lvl < 0) lvl = 0;
    if (lvl > 100) lvl = 100;
    s_level = lvl;

    float thr = s_cw_noise * 2.0f + 15.0f;
    bool key = s_cw_key;
    if (!s_cw_key && mag > thr) {
        key = true;
    } else if (s_cw_key && mag < thr * 0.6f) {
        key = false;
    }
    if (!key && mag < thr) {
        s_cw_noise = s_cw_noise * 0.95f + mag * 0.05f;
    }

    if (key) {
        if (!s_cw_key) {
            s_cw_mark_ms = 0;
            s_cw_gap_ms = 0;
            s_cw_letter_done = false;
            s_cw_word_done = false;
        }
        s_cw_mark_ms += DECODE_BLOCK_MS;
    } else {
        if (s_cw_key) {
            if (s_cw_mark_ms >= 22 && s_cw_char_len < 9) {
                s_cw_char[s_cw_char_len++] = s_cw_mark_ms >= 110 ? '-' : '.';
            }
            s_cw_mark_ms = 0;
        }
        s_cw_gap_ms += DECODE_BLOCK_MS;
        if (s_cw_gap_ms >= 180 && s_cw_char_len > 0 && !s_cw_letter_done) {
            cw_finish_char();
            s_cw_letter_done = true;
        }
        if (s_cw_gap_ms >= 420 && !s_cw_word_done) {
            text_put(' ');
            s_cw_word_done = true;
        }
    }
    s_cw_key = key;
}

static void rtty_reset(void)
{
    s_rtty_state = 0;
    s_rtty_bitcount = 0;
    s_rtty_data = 0;
    s_rtty_figs = false;
}

static void baudot_put(uint8_t code)
{
    code &= 0x1F;
    if (code == 0x1B) {
        s_rtty_figs = true;
        return;
    }
    if (code == 0x1F) {
        s_rtty_figs = false;
        return;
    }
    char c = s_rtty_figs ? s_baudot_figs[code] : s_baudot_letters[code];
    if (c) {
        text_put(c);
    }
}

static void rtty_process(void)
{
    float mark = tone_mag(2125.0f);
    float space = tone_mag(2295.0f);
    float peak = mark > space ? mark : space;
    int lvl = (int)(peak * 0.4f);
    if (lvl < 0) lvl = 0;
    if (lvl > 100) lvl = 100;
    s_level = lvl;

    int bit = (mark >= space) ? 1 : 0;
    if (peak < 20.0f) {
        bit = 1;
    }

    switch (s_rtty_state) {
    case 0:
        if (bit == 0) {
            s_rtty_state = 1;
            s_rtty_bitcount = 0;
            s_rtty_data = 0;
        }
        break;
    case 1:
        s_rtty_data |= (uint8_t)(bit << s_rtty_bitcount);
        if (++s_rtty_bitcount >= 5) {
            s_rtty_state = 2;
        }
        break;
    default:
        if (bit == 1) {
            baudot_put(s_rtty_data);
        }
        s_rtty_state = 0;
        break;
    }
}

void decode_start(void)
{
    if (s_running) {
        return;
    }
    s_wifi_prev = s_wifi_mode;
    if (s_auto_wifi_off && s_wifi_prev != 0) {
        wifi_off();
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    s_running = true;
    s_level = 0;
    text_clear();
    cw_reset();
    rtty_reset();
    if (!adc_open(s_gpio)) {
        text_clear();
        text_put('A');
        text_put('D');
        text_put('C');
        text_put(' ');
        text_put('E');
        text_put('R');
        text_put('R');
    }
}

void decode_stop(void)
{
    if (!s_running) {
        return;
    }
    if (s_autosave) {
        decode_save_now();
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
    if (!s_running) {
        return false;
    }
    s_changed = false;
    if (!adc_read_block()) {
        s_level = 0;
        return false;
    }
    switch (s_mode) {
    case DECODE_MODE_CW:   cw_process();   break;
    case DECODE_MODE_RTTY: rtty_process(); break;
    case DECODE_MODE_SSTV: sstv_push(s_block); break;
    default:
        /* FT4/FT8: 디코더 없음 — 신호 레벨만 갱신하고 조용히 둔다 */
        s_changed = true;
        break;
    }
    return s_changed;
}

void decode_set_gpio(int pin)
{
    if (pin < 0 || pin > 48) {
        return;
    }
    s_gpio = pin;
}

void decode_set_mode(int idx)
{
    switch (idx) {
    case 1:  s_mode = DECODE_MODE_RTTY; break;
    case 2:  s_mode = DECODE_MODE_FT4;  break;
    case 3:  s_mode = DECODE_MODE_FT8;  break;
    case 4:  s_mode = DECODE_MODE_SSTV; break;
    default: s_mode = DECODE_MODE_CW;   break;
    }
    s_level = 0;
    text_clear();
    cw_reset();
    rtty_reset();
    if (s_mode == DECODE_MODE_SSTV) {
        memset(s_sstv_img, 0, sizeof(s_sstv_img));
        s_sstv_col = 0;
        s_sstv_filled = 0;
    }
}

void decode_cycle_mode(void)
{
    switch (s_mode) {
    case DECODE_MODE_CW:   s_mode = DECODE_MODE_RTTY; break;
    case DECODE_MODE_RTTY: s_mode = DECODE_MODE_FT4;  break;
    case DECODE_MODE_FT4:  s_mode = DECODE_MODE_FT8;  break;
    case DECODE_MODE_FT8:  s_mode = DECODE_MODE_SSTV; break;
    default:               s_mode = DECODE_MODE_CW;   break;
    }
    if (s_mode == DECODE_MODE_SSTV) {
        memset(s_sstv_img, 0, sizeof(s_sstv_img));
        s_sstv_col = 0;
        s_sstv_filled = 0;
    }
    text_clear();
    cw_reset();
    rtty_reset();
    if (s_mode == DECODE_MODE_RTTY) {
        s_rtty_figs = false;
    }
}

void decode_cycle_gpio(int dir)
{
    int step = dir >= 0 ? 1 : 3;
    s_gpio = 11 + ((s_gpio - 11 + step) & 3);
    text_clear();
    cw_reset();
    rtty_reset();
    if (!adc_open(s_gpio)) {
        text_clear();
        text_put('A');
        text_put('D');
        text_put('C');
        text_put(' ');
        text_put('E');
        text_put('R');
        text_put('R');
    }
}

bool decode_running(void)
{
    return s_running;
}

const char *decode_mode_str(void)
{
    switch (s_mode) {
    case DECODE_MODE_CW:   return "CW";
    case DECODE_MODE_RTTY: return "RTTY";
    case DECODE_MODE_FT4:  return "FT4";
    case DECODE_MODE_FT8:  return "FT8";
    default:               return "SSTV";
    }
}

const uint8_t *decode_image(int *w, int *h, int *filled)
{
    if (w) { *w = SSTV_W; }
    if (h) { *h = SSTV_H; }
    if (filled) { *filled = s_sstv_filled; }
    return &s_sstv_img[0][0];
}

int decode_gpio(void)
{
    return s_gpio;
}

int decode_level(void)
{
    return s_level;
}

const char *decode_text(void)
{
    return s_text;
}

/* ---------------------------------------------------------- LittleFS 저장 */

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

/* 8비트 회색조 PNG (zlib stored 블록). PSRAM 버퍼에 만든 뒤 LittleFS 로. */
static bool save_sstv_png(const char *name)
{
    const int w = SSTV_W;
    const int h = SSTV_H;
    size_t raw_sz = (size_t)h * (size_t)(w + 1);
    /* raw + (stored zlib = 2 + 5/블록 + raw + 4) + (PNG 서명/청크 = 8+25+12+len+12)
       → raw 3배 + 여유. 예전 값(raw+2560)은 실제 18,439 B 를 담지 못해
       힙을 약 9.8 KB 넘겨 썼다. */
    size_t cap = raw_sz * 3 + 4096;
    uint8_t *buf = (uint8_t *)heap_caps_malloc(cap, MALLOC_CAP_SPIRAM);
    if (!buf) {
        buf = (uint8_t *)malloc(cap);
    }
    if (!buf) {
        return false;
    }
    uint8_t *raw = buf;
    for (int y = 0; y < h; ++y) {
        raw[y * (w + 1)] = 0;   /* filter: none */
        memcpy(raw + y * (w + 1) + 1, &s_sstv_img[y][0], (size_t)w);
    }
    /* zlib stream (stored) → IDAT */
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

    /* PNG 한 덩어리로 합치기: 서명 + IHDR + IDAT + IEND */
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
    ihdr[8] = 8;    /* bit depth */
    ihdr[9] = 0;    /* grayscale */
    p += put_chunk(p, "IHDR", ihdr, sizeof(ihdr));
    p += put_chunk(p, "IDAT", z, zo);
    p += put_chunk(p, "IEND", NULL, 0);
    size_t total = (size_t)(p - png);

    bool ok = flashfs_write_file(name, (const char *)png, total, false);
    heap_caps_free(buf);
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
    bool sstv = (s_mode == DECODE_MODE_SSTV);
    if (sstv) {
        if (s_sstv_filled <= 0) {
            return false;
        }
        snprintf(path, sizeof(path), "decode/sstv-%s.png", stamp);
        if (!save_sstv_png(path)) {
            return false;
        }
    } else {
        if (s_text_len <= 0) {
            return false;
        }
        char hdr[96];
        int hl = snprintf(hdr, sizeof(hdr),
                          "miniradio decode %s  GPIO %d\n\n",
                          decode_mode_str(), s_gpio);
        snprintf(path, sizeof(path), "decode/%s-%s.txt",
                 (s_mode == DECODE_MODE_CW) ? "cw" : "rtty", stamp);
        char *body = (char *)heap_caps_malloc((size_t)hl + strlen(s_text) + 2,
                                             MALLOC_CAP_SPIRAM);
        if (!body) {
            body = (char *)malloc((size_t)hl + strlen(s_text) + 2);
        }
        if (!body) {
            return false;
        }
        memcpy(body, hdr, (size_t)hl);
        memcpy(body + hl, s_text, strlen(s_text));
        body[hl + strlen(s_text)] = '\n';
        bool ok = flashfs_write_file(path, body, (size_t)hl + strlen(s_text) + 1,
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
