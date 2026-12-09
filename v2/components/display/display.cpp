/*
 * SPDX-FileCopyrightText: 2025 ESP32-SI4732 Radio
 * SPDX-FileCopyrightText: 2026 Max Arnold
 * SPDX-License-Identifier: MIT
 *
 * ST7789 LCD 드라이버 — LovyanGFX 백엔드 (8080 병렬 8비트).
 * 패널/버스/시퀀스 클래스는 원본 ats-mini-recovery Display.h에서 포팅:
 *  - RDDID 자동 감지: ST7789 원본/하이감마, GC9307 미러패널 폴백
 *  - INIT_SEQUENCE_3 (TFT_eSPI JLX240) 시퀀스, MADCTL 회전 테이블
 *  - LCD_CAM OEN 핸드오프 픽스 (Bus_Parallel8_ATSMini)
 *
 * 깜빡임 방지:
 *  - PSRAM 스프라이트(320x170 RGB565)에 모든 그리기를 수행
 *  - 변경 영역(dirty rect)만 패널로 flush
 *  - PSRAM 없으면 직접 렌더링(부분 영역 클리어로 최소화)
 * 백라이트는 LEDC PWM (0–100%, 20kHz).
 */
#include <LovyanGFX.hpp>
#include <esp_rom_gpio.h>
#include <hal/gpio_ll.h>
#include <string.h>
#include <stdlib.h>

#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include <assert.h>
#include "esp_log.h"
#include "esp_check.h"
#include "esp_timer.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_heap_caps.h"

#include "display.h"
#include "krfont.h"
#include "lgfx/utility/lgfx_qrcode.h"

static const char *TAG = "display";

#define LCD_FREQ_WRITE_HZ  20000000   /* 원본 freq_write=20MHz */
#define LCD_PANEL_WIDTH    170        /* 세로 패널 원본 폭 */
#define LCD_PANEL_OFFSET_X 35         /* 원본 offset_x=35 */

#define LCD_ID_ORIGINAL    0x8181B3u
#define LCD_ID_HIGH_GAMMA  0x858552u
#define LCD_ID_MIRRORED    0x009307u
#define LCD_CMD_RDDID      0x04

/* --------------------------------------------------------------------------
 * 원본 Display.h 클래스 포팅 (버스 OEN 픽스 / INIT_SEQUENCE_3 / GC9307)
 * ------------------------------------------------------------------------ */

class Bus_Parallel8_ATSMini : public lgfx::Bus_Parallel8
{
  bool initialized = false;

public:
  using lgfx::Bus_Parallel8::beginRead;

  bool init(void) override
  {
    if (!initialized) initialized = lgfx::Bus_Parallel8::init();
    return initialized;
  }

  void release(void) override
  {
    if (!initialized) return;
    lgfx::Bus_Parallel8::release();
    initialized = false;
  }

  void beginRead(void) override
  {
    wait();
    const auto& cfg = config();
    for (int8_t pin : cfg.pin_data)
    {
      gpio_ll_set_output_enable_ctrl(&GPIO, pin, false, false);
      gpio_ll_output_disable(&GPIO, pin);
    }

    gpio_ll_set_level(&GPIO, cfg.pin_rs, 1);
    esp_rom_gpio_connect_out_signal(cfg.pin_rs, SIG_GPIO_OUT_IDX, false, false);
    gpio_ll_set_level(&GPIO, cfg.pin_rd, 0);
  }
};

class Panel_ST7789_ATSMini : public lgfx::Panel_ST7789
{
public:
  bool highGammaDisplay = false;

  Panel_ST7789_ATSMini()
  {
    _nop_closing = false; /* 전용 CS 핀 보드 */
  }

protected:
  uint8_t getMadCtl(uint8_t rotation) const override
  {
    static constexpr uint8_t values[] =
    {
      0,
      MAD_MX | MAD_MV,
      MAD_MX | MAD_MY,
      MAD_MV | MAD_MY,
    };
    return values[rotation & 3];
  }

  const uint8_t* getInitCommands(uint8_t listno) const override
  {
    static constexpr uint8_t list0[] =
    {
      CMD_SLPOUT   , CMD_INIT_DELAY, 120,
      CMD_NORON    , 0,
      CMD_PORCTRL  , 5, 0x0B, 0x0B, 0x00, 0x33, 0x33,
      CMD_GCTRL    , 1, 0x75,
      CMD_VCOMS    , 1, 0x28,
      CMD_LCMCTRL  , 1, 0x2C,
      CMD_VDVVRHEN , 1, 0x01,
      CMD_VRHS     , 1, 0x1F,
      CMD_FRCTR2   , 1, 0x13,
      CMD_PWCTRL1  , 1, 0xA7,
      CMD_PWCTRL1  , 2, 0xA4, 0xA1,
      0xD6         , 1, 0xA1,
      CMD_PVGAMCTRL, 14, 0xF0, 0x05, 0x0A, 0x06, 0x06, 0x03, 0x2B,
                       0x32, 0x43, 0x36, 0x11, 0x10, 0x2B, 0x32,
      CMD_NVGAMCTRL, 14, 0xF0, 0x08, 0x0C, 0x0B, 0x09, 0x24, 0x2B,
                       0x22, 0x43, 0x38, 0x15, 0x16, 0x2F, 0x37,
      CMD_DISPON   , CMD_INIT_DELAY, 120,
      0xFF, 0xFF,
    };
    static constexpr uint8_t highGamma[] =
    {
      0x26, 1, 0x08, /* GAMSET: Gamma Curve 3 */
      0x55, 1, 0xB1, /* WRCACE: High enhancement, UI mode */
      0xFF, 0xFF,
    };
    if (listno == 0) return list0;
    if (listno == 1 && highGammaDisplay) return highGamma;
    return nullptr;
  }
};

class Panel_GC9307_ATSMini : public lgfx::Panel_GC9307
{
public:
  void setWindow(uint_fast16_t xs, uint_fast16_t ys,
                 uint_fast16_t xe, uint_fast16_t ye) override
  {
    /* Panel_GC9307의 하드코딩 34px 대신 설정된 offset 사용 */
    lgfx::Panel_GC9xxx::setWindow(xs, ys, xe, ye);
  }
};

class MiniLgfx : public lgfx::LGFX_Device
{
  uint32_t displayId = 0;
  Panel_ST7789_ATSMini displayPanel;
  Panel_GC9307_ATSMini gc9307Panel;
  Bus_Parallel8_ATSMini bus;

public:
  void configure(const display_config_t *cfg)
  {
    {
      auto c = bus.config();
      c.freq_write = LCD_FREQ_WRITE_HZ;
      c.pin_wr = cfg->pin_wr;
      c.pin_rd = cfg->pin_rd;
      c.pin_rs = cfg->pin_dc;
      c.pin_d0 = cfg->pin_d[0];
      c.pin_d1 = cfg->pin_d[1];
      c.pin_d2 = cfg->pin_d[2];
      c.pin_d3 = cfg->pin_d[3];
      c.pin_d4 = cfg->pin_d[4];
      c.pin_d5 = cfg->pin_d[5];
      c.pin_d6 = cfg->pin_d[6];
      c.pin_d7 = cfg->pin_d[7];
      bus.config(c);
      displayPanel.setBus(&bus);
    }
    {
      auto c = displayPanel.config();
      c.pin_cs = cfg->pin_cs;
      c.pin_rst = cfg->pin_rst;
      c.rgb_order = true;          /* LCMCTRL=0x2C(XBGR=1) → MADCTL RGB */
      c.panel_width = LCD_PANEL_WIDTH;
      c.offset_x = LCD_PANEL_OFFSET_X;
      c.dummy_read_pixel = 8;
      c.invert = true;
      c.bus_shared = false;
      displayPanel.config(c);

      auto g = gc9307Panel.config();
      g.pin_cs = c.pin_cs;
      g.pin_rst = c.pin_rst;
      g.panel_width = LCD_PANEL_WIDTH;
      g.offset_x = LCD_PANEL_OFFSET_X;
      g.bus_shared = false;
      gc9307Panel.config(g);
      gc9307Panel.setBus(&bus);
    }
    setPanel(&displayPanel);
  }

protected:
  bool init_impl(bool use_reset, bool use_clear) override
  {
    /* RDDID 읽기 전용으로 패널 초기화 테이블 없이 버스/리셋만 준비 */
    if (!displayPanel.lgfx::Panel_Device::init(use_reset)) return false;
    displayId = displayPanel.isReadable()
        ? __builtin_bswap32(displayPanel.readCommand(LCD_CMD_RDDID, 0, 3)) >> 8
        : 0;
    displayPanel.highGammaDisplay = displayId == LCD_ID_HIGH_GAMMA;
    if (displayId == LCD_ID_MIRRORED) {
      setPanel(&gc9307Panel);
    } else {
      setPanel(&displayPanel);
    }
    return lgfx::LGFX_Device::init_impl(false, use_clear);
  }

public:
  uint32_t getDisplayId() const { return displayId; }
};

/* --------------------------------------------------------------------------
 * 백라이트 (LEDC PWM, GPIO 폴백)
 * ------------------------------------------------------------------------ */

#define BL_LEDC_MODE     LEDC_LOW_SPEED_MODE
#define BL_LEDC_TIMER    LEDC_TIMER_0
#define BL_LEDC_CHANNEL  LEDC_CHANNEL_0
#define BL_LEDC_FREQ_HZ  20000   /* 가시 플리커 제거 */

static int       s_bl = -1;
static bool      s_bl_pwm;
static MiniLgfx  s_tft;
static bool      s_inited;

/* 스프라이트 (PSRAM) + dirty rect */
static lgfx::LGFX_Sprite *s_sprite;
static bool      s_use_sprite;
static int16_t   s_dx0, s_dy0, s_dx1, s_dy1;   /* [x0, x1) [y0, y1) */
static int16_t   s_w, s_h;

/* --------------------------------------------------------------------------
 * 소유 태스크 + 지연 그리기 큐
 *
 * 화면은 한 태스크만 만진다. 초기화한 태스크(메인 루프)가 소유자이고,
 * 다른 태스크(BLE 호스트·httpd·콘솔·애드온)가 그리기 API 를 부르면
 * 픽셀을 건드리지 않고 명령만 큐에 넣는다. 소유 태스크가 메인 루프에서
 * display_drain_deferred() 로 큐를 비우며 실제로 그린다.
 * ------------------------------------------------------------------------ */

typedef enum {
    DOP_NONE = 0,
    DOP_FILL_SCREEN,
    DOP_FILL_RECT,
    DOP_DRAW_RECT,
    DOP_FILL_ROUND_RECT,
    DOP_DRAW_ROUND_RECT,
    DOP_FILL_CIRCLE,
    DOP_DRAW_CIRCLE,
    DOP_LINE,
    DOP_ARC,
    DOP_TEXT,
    DOP_TEXT_PCT,
    DOP_TEXT_SCALED,
    DOP_INVALIDATE_ALL,
    DOP_FLUSH,
    DOP_SET_CLIP,
    DOP_CLEAR_CLIP,
} display_op_t;

typedef struct {
    uint8_t  op;
    uint8_t  font;
    uint8_t  datum;
    uint8_t  reserved;
    int16_t  x;
    int16_t  y;
    uint16_t w;
    uint16_t h;
    uint16_t c1;
    uint16_t c2;
    uint16_t aux;
    uint16_t toff;
    uint16_t tlen;
} display_cmd_t;

#define DISPLAY_CMD_MAX   192
#define DISPLAY_TEXT_MAX  3072

static TaskHandle_t       s_owner;
static SemaphoreHandle_t  s_cmd_mtx;
static display_cmd_t      s_cmd[DISPLAY_CMD_MAX];
static int                s_cmd_head, s_cmd_tail;
static char               s_text[DISPLAY_TEXT_MAX];
static uint16_t           s_text_len;
static bool               s_in_drain;
static uint32_t           s_cmd_dropped;

/* 프레임 계측 (flush 단위) */
static uint32_t s_flush_count;
static uint32_t s_flush_pixels;
static uint64_t s_flush_us;
static uint16_t *s_shadow;   /* 마지막으로 패널에 보낸 화면 (부분 갱신 판정용) */

static esp_err_t backlight_level(uint8_t percent);

bool display_owner_is_current(void)
{
    return s_in_drain || s_owner == NULL ||
           xTaskGetCurrentTaskHandle() == s_owner;
}

void display_set_owner_task(void *task)
{
    s_owner = task ? (TaskHandle_t)task : xTaskGetCurrentTaskHandle();
}

void *display_owner_task(void)
{
    return (void *)s_owner;
}

/* 큐가 가득 차면 그리기를 건너뛰고 횟수만 센다. */
static void defer_op(uint8_t op, int16_t x, int16_t y, uint16_t w, uint16_t h,
                     uint16_t c1, uint16_t c2, uint8_t font, uint8_t datum,
                     uint16_t aux, const char *text)
{
    if (!s_cmd_mtx) {
        return;
    }
#if defined(CONFIG_COMPILER_OPTIMIZATION_DEBUG)
    /* 디버그 빌드: 소유 태스크 밖에서 그리기를 시도하면 바로 멈춘다 */
    assert(false && "display drawn from a non-owner task");
#endif
    xSemaphoreTake(s_cmd_mtx, portMAX_DELAY);
    if (s_cmd_head - s_cmd_tail >= DISPLAY_CMD_MAX) {
        ++s_cmd_dropped;
        xSemaphoreGive(s_cmd_mtx);
        return;
    }
    display_cmd_t *d = &s_cmd[s_cmd_head % DISPLAY_CMD_MAX];
    memset(d, 0, sizeof(*d));
    d->op = op;
    d->font = font;
    d->datum = datum;
    d->aux = aux;
    d->x = x;
    d->y = y;
    d->w = w;
    d->h = h;
    d->c1 = c1;
    d->c2 = c2;
    d->aux = aux;
    if (text && *text) {
        size_t n = strlen(text);
        if (n > 511) {
            n = 511;
        }
        if ((size_t)s_text_len + n + 1 <= DISPLAY_TEXT_MAX) {
            memcpy(&s_text[s_text_len], text, n);
            s_text[s_text_len + n] = '\0';
            d->toff = s_text_len;
            d->tlen = (uint16_t)(n + 1);
            s_text_len = (uint16_t)(s_text_len + n + 1);
        }
    }
    ++s_cmd_head;
    xSemaphoreGive(s_cmd_mtx);
}

int display_drain_deferred(void)
{
    int n = 0;
    if (!s_cmd_mtx || !display_owner_is_current()) {
        return 0;
    }
    while (1) {
        display_cmd_t c;
        xSemaphoreTake(s_cmd_mtx, portMAX_DELAY);
        if (s_cmd_tail >= s_cmd_head) {
            /* 큐가 비면 문자열 버퍼도 되감는다 */
            s_text_len = 0;
            s_cmd_tail = 0;
            s_cmd_head = 0;
            xSemaphoreGive(s_cmd_mtx);
            break;
        }
        c = s_cmd[s_cmd_tail % DISPLAY_CMD_MAX];
        ++s_cmd_tail;
        xSemaphoreGive(s_cmd_mtx);

        const char *text = c.tlen ? &s_text[c.toff] : NULL;
        s_in_drain = true;
        switch (c.op) {
        case DOP_FILL_SCREEN:      display_fill_screen(c.c1); break;
        case DOP_FILL_RECT:        display_fill_rect(c.x, c.y, c.w, c.h, c.c1); break;
        case DOP_DRAW_RECT:        display_draw_rect(c.x, c.y, c.w, c.h, c.c1); break;
        case DOP_FILL_ROUND_RECT:  display_fill_round_rect(c.x, c.y, c.w, c.h, c.aux, c.c1); break;
        case DOP_DRAW_ROUND_RECT:  display_draw_round_rect(c.x, c.y, c.w, c.h, c.aux, c.c1); break;
        case DOP_FILL_CIRCLE:      display_fill_circle(c.x, c.y, c.w, c.c1); break;
        case DOP_DRAW_CIRCLE:      display_draw_circle(c.x, c.y, c.w, c.c1); break;
        case DOP_LINE:             display_draw_line(c.x, c.y, (int16_t)c.w, (int16_t)c.h, c.c1); break;
        case DOP_ARC:              display_draw_arc(c.x, c.y, c.w, c.h, c.aux, c.c1); break;
        case DOP_TEXT:
            if (text) display_draw_text(c.x, c.y, text, (display_font_t)c.font,
                                        c.c1, c.c2, (display_datum_t)c.datum);
            break;
        case DOP_TEXT_PCT:
            if (text) display_draw_text_pct(c.x, c.y, text,
                                            (display_font_t)c.font, c.c1, c.c2,
                                            (display_datum_t)c.datum, c.aux);
            break;
        case DOP_TEXT_SCALED:
            if (text) display_draw_text_scaled(c.x, c.y, text,
                                               (display_font_t)c.font, c.c1, c.c2,
                                               (display_datum_t)c.datum, c.aux);
            break;
        case DOP_INVALIDATE_ALL:   display_invalidate_all(); break;
        case DOP_SET_CLIP:         display_set_clip(c.x, c.y, c.w, c.h); break;
        case DOP_CLEAR_CLIP:       display_clear_clip(); break;
        case DOP_FLUSH:            display_flush(); break;
        default: break;
        }
        s_in_drain = false;
        ++n;
    }
    return n;
}

uint32_t display_cmd_dropped(void)
{
    return s_cmd_dropped;
}

void display_stats(uint32_t *flushes, uint32_t *pixels, uint64_t *us)
{
    if (flushes) *flushes = s_flush_count;
    if (pixels)  *pixels  = s_flush_pixels;
    if (us)      *us      = s_flush_us;
}

void display_stats_reset(void)
{
    s_flush_count = 0;
    s_flush_pixels = 0;
    s_flush_us = 0;
}

static esp_err_t backlight_init(int pin, uint8_t percent)
{
    s_bl = pin;
    if (pin < 0) {
        return ESP_OK;
    }
    ledc_timer_config_t tcfg = {};
    tcfg.speed_mode = BL_LEDC_MODE;
    tcfg.duty_resolution = LEDC_TIMER_8_BIT;
    tcfg.timer_num = BL_LEDC_TIMER;
    tcfg.freq_hz = BL_LEDC_FREQ_HZ;
    tcfg.clk_cfg = LEDC_AUTO_CLK;
    esp_err_t err = ledc_timer_config(&tcfg);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "ledc timer failed (%s), GPIO fallback", esp_err_to_name(err));
        gpio_config_t io = {};
        io.pin_bit_mask = 1ULL << pin;
        io.mode = GPIO_MODE_OUTPUT;
        ESP_RETURN_ON_ERROR(gpio_config(&io), TAG, "bl gpio");
        gpio_set_level((gpio_num_t)pin, percent ? 1 : 0);
        s_bl_pwm = false;
        return ESP_OK;
    }
    ledc_channel_config_t ccfg = {};
    ccfg.gpio_num = pin;
    ccfg.speed_mode = BL_LEDC_MODE;
    ccfg.channel = BL_LEDC_CHANNEL;
    ccfg.timer_sel = BL_LEDC_TIMER;
    ccfg.duty = 0;
    ccfg.hpoint = 0;
    ESP_RETURN_ON_ERROR(ledc_channel_config(&ccfg), TAG, "bl channel");
    s_bl_pwm = true;
    return backlight_level(percent);
}

static esp_err_t backlight_level(uint8_t percent)
{
    ESP_RETURN_ON_FALSE(s_bl >= 0, ESP_ERR_NOT_SUPPORTED, TAG, "no bl pin");
    if (percent > 100) {
        percent = 100;
    }
    if (s_bl_pwm) {
        uint32_t duty = (uint32_t)percent * 255 / 100;
        ESP_RETURN_ON_ERROR(ledc_set_duty(BL_LEDC_MODE, BL_LEDC_CHANNEL, duty),
                            TAG, "set duty");
        return ledc_update_duty(BL_LEDC_MODE, BL_LEDC_CHANNEL);
    }
    gpio_set_level((gpio_num_t)s_bl, percent ? 1 : 0);
    return ESP_OK;
}

/* --------------------------------------------------------------------------
 * dirty rect + 스프라이트
 * ------------------------------------------------------------------------ */

static void dirty_reset(void)
{
    s_dx0 = s_w;  s_dy0 = s_h;
    s_dx1 = 0;    s_dy1 = 0;
}

void display_mark_dirty(int16_t x, int16_t y, uint16_t w, uint16_t h)
{
    if (w == 0 || h == 0) {
        return;
    }
    if (!display_owner_is_current()) {
        return;
    }
    int32_t x0 = x, y0 = y;
    int32_t x1 = (int32_t)x + w, y1 = (int32_t)y + h;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > s_w) x1 = s_w;
    if (y1 > s_h) y1 = s_h;
    if (x0 >= x1 || y0 >= y1) {
        return;
    }
    if (x0 < s_dx0) s_dx0 = (int16_t)x0;
    if (y0 < s_dy0) s_dy0 = (int16_t)y0;
    if (x1 > s_dx1) s_dx1 = (int16_t)x1;
    if (y1 > s_dy1) s_dy1 = (int16_t)y1;
}

void display_invalidate_all(void)
{
    if (!display_owner_is_current()) {
        defer_op(DOP_INVALIDATE_ALL, 0, 0, 0, 0, 0, 0, 0, 0, 0, NULL);
        return;
    }
    display_mark_dirty(0, 0, (uint16_t)s_w, (uint16_t)s_h);
}

void display_clear_dirty(void)
{
    dirty_reset();
}

/* 그리기 대상: 스프라이트 또는 패널 */
static inline lgfx::LovyanGFX *canvas(void)
{
    return s_use_sprite ? (lgfx::LovyanGFX *)s_sprite : (lgfx::LovyanGFX *)&s_tft;
}

esp_err_t display_flush(void)
{
    if (!s_inited) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!display_owner_is_current()) {
        /* 다른 태스크는 직접 전송하지 않고 소유 태스크에 요청만 남긴다 */
        defer_op(DOP_FLUSH, 0, 0, 0, 0, 0, 0, 0, 0, 0, NULL);
        return ESP_OK;
    }
    if (s_dx1 <= s_dx0 || s_dy1 <= s_dy0) {
        return ESP_OK;
    }
    if (!s_use_sprite) {
        dirty_reset();
        return ESP_OK;
    }
    int32_t x = s_dx0, y = s_dy0;
    int32_t w = s_dx1 - s_dx0, h = s_dy1 - s_dy0;
    int64_t t0 = esp_timer_get_time();
    /* 스프라이트 버퍼에서 dirty 영역만 pushImage */
    const uint16_t *buf = (const uint16_t *)s_sprite->getBuffer();
    if (buf) {
        int32_t stride = s_sprite->width();
        int32_t sx = x, sy = y, sw = w, sh = h;

        /* 부분 갱신: dirty 영역 중 실제로 픽셀이 바뀐 행/열만 보낸다.
           정지 화면의 재그리기나 애드온/디코더의 작은 변화가
           전체 화면 전송이 되는 것을 막는다. */
        if (s_shadow) {
            int32_t top = h, bot = -1, left = w, right = -1;
            for (int32_t row = 0; row < h; ++row) {
                const uint16_t *src = buf + (int32_t)(y + row) * stride + x;
                const uint16_t *dst = s_shadow + (int32_t)(y + row) * stride + x;
                if (memcmp(src, dst, (size_t)w * 2) == 0) {
                    continue;
                }
                if (row < top) {
                    top = row;
                }
                bot = row;
                int32_t c0 = 0;
                while (c0 < w && src[c0] == dst[c0]) {
                    ++c0;
                }
                int32_t c1 = w - 1;
                while (c1 > c0 && src[c1] == dst[c1]) {
                    --c1;
                }
                if (c0 < left) {
                    left = c0;
                }
                if (c1 > right) {
                    right = c1;
                }
            }
            if (bot < top) {
                /* 바뀐 픽셀 없음: 전송할 것이 없다 */
                dirty_reset();
                return ESP_OK;
            }
            sx = x + left;
            sy = y + top;
            sw = right - left + 1;
            sh = bot - top + 1;
        }

        s_tft.startWrite();
        s_tft.setAddrWindow(sx, sy, sw, sh);
        for (int32_t row = 0; row < sh; ++row) {
            s_tft.writePixels(&buf[(sy + row) * stride + sx], sw);
        }
        s_tft.endWrite();

        if (s_shadow) {
            for (int32_t row = 0; row < h; ++row) {
                memcpy(s_shadow + (int32_t)(y + row) * stride + x,
                       buf + (int32_t)(y + row) * stride + x,
                       (size_t)w * 2);
            }
        }
        s_flush_us += (uint64_t)(esp_timer_get_time() - t0);
        s_flush_pixels += (uint32_t)(sw * sh);
        ++s_flush_count;
    }
    dirty_reset();
    return ESP_OK;
}

/* --------------------------------------------------------------------------
 * C API
 * ------------------------------------------------------------------------ */

esp_err_t display_init(const display_config_t *cfg)
{
    ESP_RETURN_ON_FALSE(cfg && cfg->width && cfg->height, ESP_ERR_INVALID_ARG,
                        TAG, "bad cfg");

    s_w = (int16_t)cfg->width;
    s_h = (int16_t)cfg->height;
    dirty_reset();
    if (!s_cmd_mtx) {
        s_cmd_mtx = xSemaphoreCreateMutex();
    }
    if (s_owner == NULL) {
        s_owner = xTaskGetCurrentTaskHandle();
    }

    s_tft.configure(cfg);
    if (!s_tft.init()) {
        ESP_LOGE(TAG, "LovyanGFX init failed");
        return ESP_FAIL;
    }
    if (cfg->rotate_landscape) {
        s_tft.setRotation(3);
    }

    uint32_t id = s_tft.getDisplayId();
    const char *kind = "unknown";
    if (id == LCD_ID_ORIGINAL)        kind = "ST7789 original";
    else if (id == LCD_ID_HIGH_GAMMA) kind = "ST7789 high-gamma";
    else if (id == LCD_ID_MIRRORED)   kind = "GC9307 mirrored";
    ESP_LOGI(TAG, "LovyanGFX init ok (%ux%u, panel 0x%06lX %s, pclk %d MHz)",
             cfg->width, cfg->height, (unsigned long)id, kind,
             LCD_FREQ_WRITE_HZ / 1000000);

    /* 스프라이트 생성 (PSRAM 우선) */
    size_t need = (size_t)cfg->width * cfg->height * 2;
    s_sprite = new lgfx::LGFX_Sprite(&s_tft);
    if (s_sprite) {
        s_sprite->setColorDepth(16);
        s_sprite->setPsram(cfg->use_psram);
        if (s_sprite->createSprite(cfg->width, cfg->height)) {
            s_use_sprite = true;
            /* 그리기는 항상 패널 안으로 클립한다 (음수/초과 좌표 차단) */
            s_sprite->setClipRect(0, 0, cfg->width, cfg->height);
            s_sprite->fillScreen(0);
            ESP_LOGI(TAG, "sprite %ux%u (%u KB, %s)", cfg->width, cfg->height,
                     (unsigned)(need / 1024), cfg->use_psram ? "PSRAM" : "internal");
            if (!s_shadow) {
                s_shadow = (uint16_t *)heap_caps_malloc(need,
                                                        MALLOC_CAP_SPIRAM |
                                                        MALLOC_CAP_8BIT);
                if (s_shadow) {
                    memset(s_shadow, 0, need);
                }
            }
        } else {
            ESP_LOGW(TAG, "sprite alloc failed — direct render");
            delete s_sprite;
            s_sprite = nullptr;
        }
    }

    ESP_RETURN_ON_ERROR(backlight_init(cfg->pin_bl, 0), TAG, "backlight");
    s_inited = true;
    return ESP_OK;
}

bool display_has_sprite(void)
{
    return s_use_sprite;
}

esp_err_t display_capture_png(void **data, size_t *len)
{
    if (!s_inited || !s_use_sprite || !data || !len) {
        return ESP_ERR_INVALID_STATE;
    }
    size_t n = 0;
    void *png = s_sprite->createPng(&n, 0, 0, s_w, s_h);
    if (!png || n == 0) {
        free(png);
        return ESP_FAIL;
    }
    *data = png;
    *len = n;
    return ESP_OK;
}

void display_capture_free(void *data)
{
    free(data);
}

esp_err_t display_fill_screen(uint16_t color)
{
    ESP_RETURN_ON_FALSE(s_inited, ESP_ERR_INVALID_STATE, TAG, "not init");
    if (!display_owner_is_current()) {
        defer_op(DOP_FILL_SCREEN, 0, 0, 0, 0, color, 0, 0, 0, 0, NULL);
        return ESP_OK;
    }
    canvas()->fillRect(0, 0, s_w, s_h, color);
    display_invalidate_all();
    return ESP_OK;
}

esp_err_t display_fill_rect(int16_t x, int16_t y, uint16_t w, uint16_t h,
                            uint16_t color)
{
    ESP_RETURN_ON_FALSE(s_inited, ESP_ERR_INVALID_STATE, TAG, "not init");
    if (!display_owner_is_current()) {
        defer_op(DOP_FILL_RECT, x, y, w, h, color, 0, 0, 0, 0, NULL);
        return ESP_OK;
    }
    canvas()->fillRect(x, y, w, h, color);
    display_mark_dirty(x, y, w, h);
    return ESP_OK;
}

esp_err_t display_draw_qr(const char *text, int16_t x, int16_t y,
                          uint8_t scale, uint16_t fg, uint16_t bg)
{
    ESP_RETURN_ON_FALSE(s_inited, ESP_ERR_INVALID_STATE, TAG, "not init");
    ESP_RETURN_ON_FALSE(text && scale > 0, ESP_ERR_INVALID_ARG, TAG, "bad qr");
    if (!display_owner_is_current()) {
        ESP_LOGW(TAG, "qr draw ignored (not the display task)");
        return ESP_ERR_INVALID_STATE;
    }

    static uint8_t modules[256];
    QRCode qr;
    if (lgfx_qrcode_initText(&qr, modules, 3, ECC_LOW, text) != 0) {
        return ESP_ERR_INVALID_ARG;
    }

    int16_t w = (int16_t)qr.size * scale;
    canvas()->fillRect(x, y, w, w, bg);
    for (uint8_t my = 0; my < qr.size; ++my) {
        for (uint8_t mx = 0; mx < qr.size; ++mx) {
            if (lgfx_qrcode_getModule(&qr, mx, my)) {
                canvas()->fillRect(x + mx * scale, y + my * scale,
                                   scale, scale, fg);
            }
        }
    }
    display_mark_dirty(x, y, (uint16_t)w, (uint16_t)w);
    return ESP_OK;
}

esp_err_t display_draw_line(int16_t x0, int16_t y0, int16_t x1, int16_t y1,
                            uint16_t color)
{
    ESP_RETURN_ON_FALSE(s_inited, ESP_ERR_INVALID_STATE, TAG, "not init");
    if (!display_owner_is_current()) {
        defer_op(DOP_LINE, x0, y0, (uint16_t)(int16_t)x1, (uint16_t)(int16_t)y1,
                 color, 0, 0, 0, 0, NULL);
        return ESP_OK;
    }
    canvas()->drawLine(x0, y0, x1, y1, color);
    int16_t x = x0 < x1 ? x0 : x1;
    int16_t y = y0 < y1 ? y0 : y1;
    uint16_t w = (uint16_t)((x0 < x1 ? x1 - x0 : x0 - x1) + 1);
    uint16_t h = (uint16_t)((y0 < y1 ? y1 - y0 : y0 - y1) + 1);
    display_mark_dirty(x, y, w, h);
    return ESP_OK;
}

esp_err_t display_set_clip(int16_t x, int16_t y, uint16_t w, uint16_t h)
{
    ESP_RETURN_ON_FALSE(s_inited, ESP_ERR_INVALID_STATE, TAG, "not init");
    if (!display_owner_is_current()) {
        defer_op(DOP_SET_CLIP, x, y, w, h, 0, 0, 0, 0, 0, NULL);
        return ESP_OK;
    }
    canvas()->setClipRect(x, y, w, h);
    return ESP_OK;
}

void display_clear_clip(void)
{
    if (!display_owner_is_current()) {
        defer_op(DOP_CLEAR_CLIP, 0, 0, 0, 0, 0, 0, 0, 0, 0, NULL);
        return;
    }
    if (s_inited) {
        canvas()->clearClipRect();
    }
}

esp_err_t display_draw_rgb565(int16_t x, int16_t y, uint16_t w, uint16_t h,
                              const uint16_t *data)
{
    ESP_RETURN_ON_FALSE(s_inited, ESP_ERR_INVALID_STATE, TAG, "not init");
    ESP_RETURN_ON_FALSE(data && w && h, ESP_ERR_INVALID_ARG, TAG, "bad blit");
    if (!display_owner_is_current()) {
        ESP_LOGW(TAG, "blit ignored (not the display task)");
        return ESP_ERR_INVALID_STATE;
    }
    canvas()->pushImage(x, y, w, h, data);
    display_mark_dirty(x, y, w, h);
    return ESP_OK;
}

esp_err_t display_draw_rect(int16_t x, int16_t y, uint16_t w, uint16_t h,
                            uint16_t color)
{
    ESP_RETURN_ON_FALSE(s_inited, ESP_ERR_INVALID_STATE, TAG, "not init");
    if (!display_owner_is_current()) {
        defer_op(DOP_DRAW_RECT, x, y, w, h, color, 0, 0, 0, 0, NULL);
        return ESP_OK;
    }
    canvas()->drawRect(x, y, w, h, color);
    display_mark_dirty(x, y, w, h);
    return ESP_OK;
}

esp_err_t display_fill_round_rect(int16_t x, int16_t y, uint16_t w, uint16_t h,
                                  uint16_t r, uint16_t color)
{
    ESP_RETURN_ON_FALSE(s_inited, ESP_ERR_INVALID_STATE, TAG, "not init");
    if (!display_owner_is_current()) {
        defer_op(DOP_FILL_ROUND_RECT, x, y, w, h, color, 0, 0, 0, r, NULL);
        return ESP_OK;
    }
    canvas()->fillRoundRect(x, y, w, h, r, color);
    display_mark_dirty(x, y, w, h);
    return ESP_OK;
}

esp_err_t display_draw_round_rect(int16_t x, int16_t y, uint16_t w, uint16_t h,
                                  uint16_t r, uint16_t color)
{
    ESP_RETURN_ON_FALSE(s_inited, ESP_ERR_INVALID_STATE, TAG, "not init");
    if (!display_owner_is_current()) {
        defer_op(DOP_DRAW_ROUND_RECT, x, y, w, h, color, 0, 0, 0, r, NULL);
        return ESP_OK;
    }
    canvas()->drawRoundRect(x, y, w, h, r, color);
    display_mark_dirty(x, y, w, h);
    return ESP_OK;
}

esp_err_t display_fill_circle(int16_t cx, int16_t cy, uint16_t r, uint16_t color)
{
    ESP_RETURN_ON_FALSE(s_inited, ESP_ERR_INVALID_STATE, TAG, "not init");
    if (!display_owner_is_current()) {
        defer_op(DOP_FILL_CIRCLE, cx, cy, r, 0, color, 0, 0, 0, 0, NULL);
        return ESP_OK;
    }
    canvas()->fillCircle(cx, cy, r, color);
    display_mark_dirty((int16_t)(cx - r), (int16_t)(cy - r),
                       (uint16_t)(r * 2 + 1), (uint16_t)(r * 2 + 1));
    return ESP_OK;
}

esp_err_t display_draw_circle(int16_t cx, int16_t cy, uint16_t r, uint16_t color)
{
    ESP_RETURN_ON_FALSE(s_inited, ESP_ERR_INVALID_STATE, TAG, "not init");
    if (!display_owner_is_current()) {
        defer_op(DOP_DRAW_CIRCLE, cx, cy, r, 0, color, 0, 0, 0, 0, NULL);
        return ESP_OK;
    }
    canvas()->drawCircle(cx, cy, r, color);
    display_mark_dirty((int16_t)(cx - r), (int16_t)(cy - r),
                       (uint16_t)(r * 2 + 1), (uint16_t)(r * 2 + 1));
    return ESP_OK;
}

/* 0..359도 단위원 테이블 {sin, -cos} * 1000 — 0도가 12시, 시계방향 */
static const int16_t ARC_UNIT[360][2] = {
    {   0,-1000}, {  17,-1000}, {  35, -999}, {  52, -999}, {  70, -998}, {  87, -996},
    { 105, -995}, { 122, -993}, { 139, -990}, { 156, -988}, { 174, -985}, { 191, -982},
    { 208, -978}, { 225, -974}, { 242, -970}, { 259, -966}, { 276, -961}, { 292, -956},
    { 309, -951}, { 326, -946}, { 342, -940}, { 358, -934}, { 375, -927}, { 391, -921},
    { 407, -914}, { 423, -906}, { 438, -899}, { 454, -891}, { 469, -883}, { 485, -875},
    { 500, -866}, { 515, -857}, { 530, -848}, { 545, -839}, { 559, -829}, { 574, -819},
    { 588, -809}, { 602, -799}, { 616, -788}, { 629, -777}, { 643, -766}, { 656, -755},
    { 669, -743}, { 682, -731}, { 695, -719}, { 707, -707}, { 719, -695}, { 731, -682},
    { 743, -669}, { 755, -656}, { 766, -643}, { 777, -629}, { 788, -616}, { 799, -602},
    { 809, -588}, { 819, -574}, { 829, -559}, { 839, -545}, { 848, -530}, { 857, -515},
    { 866, -500}, { 875, -485}, { 883, -469}, { 891, -454}, { 899, -438}, { 906, -423},
    { 914, -407}, { 921, -391}, { 927, -375}, { 934, -358}, { 940, -342}, { 946, -326},
    { 951, -309}, { 956, -292}, { 961, -276}, { 966, -259}, { 970, -242}, { 974, -225},
    { 978, -208}, { 982, -191}, { 985, -174}, { 988, -156}, { 990, -139}, { 993, -122},
    { 995, -105}, { 996,  -87}, { 998,  -70}, { 999,  -52}, { 999,  -35}, {1000,  -17},
    {1000,    0}, {1000,   17}, { 999,   35}, { 999,   52}, { 998,   70}, { 996,   87},
    { 995,  105}, { 993,  122}, { 990,  139}, { 988,  156}, { 985,  174}, { 982,  191},
    { 978,  208}, { 974,  225}, { 970,  242}, { 966,  259}, { 961,  276}, { 956,  292},
    { 951,  309}, { 946,  326}, { 940,  342}, { 934,  358}, { 927,  375}, { 921,  391},
    { 914,  407}, { 906,  423}, { 899,  438}, { 891,  454}, { 883,  469}, { 875,  485},
    { 866,  500}, { 857,  515}, { 848,  530}, { 839,  545}, { 829,  559}, { 819,  574},
    { 809,  588}, { 799,  602}, { 788,  616}, { 777,  629}, { 766,  643}, { 755,  656},
    { 743,  669}, { 731,  682}, { 719,  695}, { 707,  707}, { 695,  719}, { 682,  731},
    { 669,  743}, { 656,  755}, { 643,  766}, { 629,  777}, { 616,  788}, { 602,  799},
    { 588,  809}, { 574,  819}, { 559,  829}, { 545,  839}, { 530,  848}, { 515,  857},
    { 500,  866}, { 485,  875}, { 469,  883}, { 454,  891}, { 438,  899}, { 423,  906},
    { 407,  914}, { 391,  921}, { 375,  927}, { 358,  934}, { 342,  940}, { 326,  946},
    { 309,  951}, { 292,  956}, { 276,  961}, { 259,  966}, { 242,  970}, { 225,  974},
    { 208,  978}, { 191,  982}, { 174,  985}, { 156,  988}, { 139,  990}, { 122,  993},
    { 105,  995}, {  87,  996}, {  70,  998}, {  52,  999}, {  35,  999}, {  17, 1000},
    {   0, 1000}, { -17, 1000}, { -35,  999}, { -52,  999}, { -70,  998}, { -87,  996},
    {-105,  995}, {-122,  993}, {-139,  990}, {-156,  988}, {-174,  985}, {-191,  982},
    {-208,  978}, {-225,  974}, {-242,  970}, {-259,  966}, {-276,  961}, {-292,  956},
    {-309,  951}, {-326,  946}, {-342,  940}, {-358,  934}, {-375,  927}, {-391,  921},
    {-407,  914}, {-423,  906}, {-438,  899}, {-454,  891}, {-469,  883}, {-485,  875},
    {-500,  866}, {-515,  857}, {-530,  848}, {-545,  839}, {-559,  829}, {-574,  819},
    {-588,  809}, {-602,  799}, {-616,  788}, {-629,  777}, {-643,  766}, {-656,  755},
    {-669,  743}, {-682,  731}, {-695,  719}, {-707,  707}, {-719,  695}, {-731,  682},
    {-743,  669}, {-755,  656}, {-766,  643}, {-777,  629}, {-788,  616}, {-799,  602},
    {-809,  588}, {-819,  574}, {-829,  559}, {-839,  545}, {-848,  530}, {-857,  515},
    {-866,  500}, {-875,  485}, {-883,  469}, {-891,  454}, {-899,  438}, {-906,  423},
    {-914,  407}, {-921,  391}, {-927,  375}, {-934,  358}, {-940,  342}, {-946,  326},
    {-951,  309}, {-956,  292}, {-961,  276}, {-966,  259}, {-970,  242}, {-974,  225},
    {-978,  208}, {-982,  191}, {-985,  174}, {-988,  156}, {-990,  139}, {-993,  122},
    {-995,  105}, {-996,   87}, {-998,   70}, {-999,   52}, {-999,   35}, {-1000,   17},
    {-1000,    0}, {-1000,  -17}, {-999,  -35}, {-999,  -52}, {-998,  -70}, {-996,  -87},
    {-995, -105}, {-993, -122}, {-990, -139}, {-988, -156}, {-985, -174}, {-982, -191},
    {-978, -208}, {-974, -225}, {-970, -242}, {-966, -259}, {-961, -276}, {-956, -292},
    {-951, -309}, {-946, -326}, {-940, -342}, {-934, -358}, {-927, -375}, {-921, -391},
    {-914, -407}, {-906, -423}, {-899, -438}, {-891, -454}, {-883, -469}, {-875, -485},
    {-866, -500}, {-857, -515}, {-848, -530}, {-839, -545}, {-829, -559}, {-819, -574},
    {-809, -588}, {-799, -602}, {-788, -616}, {-777, -629}, {-766, -643}, {-755, -656},
    {-743, -669}, {-731, -682}, {-719, -695}, {-707, -707}, {-695, -719}, {-682, -731},
    {-669, -743}, {-656, -755}, {-643, -766}, {-629, -777}, {-616, -788}, {-602, -799},
    {-588, -809}, {-574, -819}, {-559, -829}, {-545, -839}, {-530, -848}, {-515, -857},
    {-500, -866}, {-485, -875}, {-469, -883}, {-454, -891}, {-438, -899}, {-423, -906},
    {-407, -914}, {-391, -921}, {-375, -927}, {-358, -934}, {-342, -940}, {-326, -946},
    {-309, -951}, {-292, -956}, {-276, -961}, {-259, -966}, {-242, -970}, {-225, -974},
    {-208, -978}, {-191, -982}, {-174, -985}, {-156, -988}, {-139, -990}, {-122, -993},
    {-105, -995}, { -87, -996}, { -70, -998}, { -52, -999}, { -35, -999}, { -17,-1000},
};

esp_err_t display_draw_arc(int16_t cx, int16_t cy, uint16_t r_out, uint16_t r_in,
                           uint16_t end_deg, uint16_t color)
{
    ESP_RETURN_ON_FALSE(s_inited, ESP_ERR_INVALID_STATE, TAG, "not init");
    if (!display_owner_is_current()) {
        defer_op(DOP_ARC, cx, cy, r_out, r_in, color, 0, 0, 0, end_deg, NULL);
        return ESP_OK;
    }
    if (r_out < r_in) {
        uint16_t t = r_out; r_out = r_in; r_in = t;
    }
    if (end_deg > 360) {
        end_deg = 360;
    }
    lgfx::LovyanGFX *c = canvas();
    for (uint16_t deg = 0; deg < end_deg; ++deg) {
        int16_t ux = ARC_UNIT[deg][0];
        int16_t uy = ARC_UNIT[deg][1];
        for (uint16_t rr = r_in; rr <= r_out; ++rr) {
            c->drawPixel((int16_t)(cx + (ux * rr) / 1000),
                         (int16_t)(cy + (uy * rr) / 1000), color);
        }
    }
    display_mark_dirty((int16_t)(cx - r_out), (int16_t)(cy - r_out),
                       (uint16_t)(r_out * 2 + 1), (uint16_t)(r_out * 2 + 1));
    return ESP_OK;
}

esp_err_t display_read_rect(int16_t x, int16_t y, uint16_t w, uint16_t h,
                            uint16_t *out)
{
    ESP_RETURN_ON_FALSE(s_inited && out && w && h, ESP_ERR_INVALID_ARG, TAG,
                        "bad read");
    ESP_RETURN_ON_FALSE(s_use_sprite, ESP_ERR_NOT_SUPPORTED, TAG, "no sprite");
    s_sprite->readRect(x, y, w, h, out);
    return ESP_OK;
}


static const lgfx::IFont *font_of(display_font_t font)
{
    switch (font) {
    case DISPLAY_FONT_TINY:  return &lgfx::fonts::Font0;
    case DISPLAY_FONT_SMALL: return &lgfx::fonts::Font2;
    case DISPLAY_FONT_LARGE: return &lgfx::fonts::Font4;
    case DISPLAY_FONT_DIGIT: return &lgfx::fonts::Font7;
    case DISPLAY_FONT_HERO:  return &lgfx::fonts::Font6;
    case DISPLAY_FONT_TEXT48: return &lgfx::fonts::AsciiFont24x48;
    }
    return &lgfx::fonts::Font0;
}

static lgfx::textdatum_t datum_of(display_datum_t datum)
{
    switch (datum) {
    case DISPLAY_DATUM_TC: return lgfx::TC_DATUM;
    case DISPLAY_DATUM_TR: return lgfx::TR_DATUM;
    case DISPLAY_DATUM_ML: return lgfx::ML_DATUM;
    case DISPLAY_DATUM_MC: return lgfx::MC_DATUM;
    case DISPLAY_DATUM_MR: return lgfx::MR_DATUM;
    case DISPLAY_DATUM_BL: return lgfx::BL_DATUM;
    case DISPLAY_DATUM_BC: return lgfx::BC_DATUM;
    case DISPLAY_DATUM_BR: return lgfx::BR_DATUM;
    case DISPLAY_DATUM_TL: break;
    }
    return lgfx::TL_DATUM;
}

/* 퍼센트 배율 → 정수 배율.
   비트맵 폰트를 분수 배율로 늘리면 열/행이 1px 씩 복제되어 획이 울퉁불퉁해지고
   안티에일리어싱된 것처럼 번져 보인다. 그래서 100% 미만은 1x, 150% 이상은 2x 로
   반올림하고 그 사이는 1x 로 그린다. */
static uint8_t pct_scale(uint16_t pct)
{
    if (pct >= 250) {
        return 3;
    }
    if (pct >= 150) {
        return 2;
    }
    return 1;
}

/* UTF-8 mixed text: ASCII keeps the device font, Hangul uses the 16x16
   bitmap cells, anything else becomes a hollow box. */
static bool text_has_wide(const char *text)
{
    for (const unsigned char *p = (const unsigned char *)text; *p; ++p) {
        if (*p >= 0x80) {
            return true;
        }
    }
    return false;
}

static uint16_t mixed_width(lgfx::LovyanGFX *c, const char *text)
{
    uint16_t w = 0;
    char one[2] = {0, 0};
    while (*text) {
        int len = 1;
        uint32_t cp = krfont_utf8_next(text, &len);
        if (cp < 0x80) {
            one[0] = (char)cp;
            w = (uint16_t)(w + c->textWidth(one));
        } else {
            w = (uint16_t)(w + KRFONT_W);
        }
        text += len;
    }
    return w;
}

static uint16_t draw_mixed(int16_t x, int16_t y, const char *text,
                           display_font_t font, uint16_t fg, uint16_t bg,
                           display_datum_t datum)
{
    lgfx::LovyanGFX *c = canvas();
    c->setFont(font_of(font));
    uint16_t w = mixed_width(c, text);
    int16_t fh = (int16_t)c->fontHeight();
    int16_t th = (fh > KRFONT_H) ? fh : KRFONT_H;

    int16_t tx = x, ty = y;
    switch (datum) {
    case DISPLAY_DATUM_TC: tx = (int16_t)(x - w / 2); ty = y; break;
    case DISPLAY_DATUM_TR: tx = (int16_t)(x - w);     ty = y; break;
    case DISPLAY_DATUM_ML: tx = x;          ty = (int16_t)(y - th / 2); break;
    case DISPLAY_DATUM_MC: tx = (int16_t)(x - w / 2); ty = (int16_t)(y - th / 2); break;
    case DISPLAY_DATUM_MR: tx = (int16_t)(x - w);     ty = (int16_t)(y - th / 2); break;
    case DISPLAY_DATUM_BL: tx = x;          ty = (int16_t)(y - th); break;
    case DISPLAY_DATUM_BC: tx = (int16_t)(x - w / 2); ty = (int16_t)(y - th); break;
    case DISPLAY_DATUM_BR: tx = (int16_t)(x - w);     ty = (int16_t)(y - th); break;
    case DISPLAY_DATUM_TL: break;
    }

    c->setTextDatum(lgfx::TL_DATUM);
    c->setTextColor(fg, bg);
    int16_t cx = tx;
    int16_t gy = (int16_t)(ty + (th - KRFONT_H) / 2);
    char one[2] = {0, 0};
    while (*text) {
        int len = 1;
        uint32_t cp = krfont_utf8_next(text, &len);
        if (cp < 0x80) {
            one[0] = (char)cp;
            c->drawString(one, cx, ty);
            cx = (int16_t)(cx + c->textWidth(one));
        } else {
            const uint8_t *g = krfont16_glyph(cp);
            if (!g) {
                g = cyrfont16_glyph(cp);
            }
            for (int row = 0; row < KRFONT_H; ++row) {
                if (!g) {
                    /* unknown glyph: hollow box */
                    bool edge = row == 0 || row == KRFONT_H - 1;
                    for (int col = 0; col < KRFONT_W; ++col) {
                        bool on = edge || col == 0 || col == KRFONT_W - 1;
                        c->drawPixel((int16_t)(cx + col),
                                     (int16_t)(gy + row), on ? fg : bg);
                    }
                    continue;
                }
                uint16_t bits = (uint16_t)((g[row * 2] << 8) | g[row * 2 + 1]);
                for (int col = 0; col < KRFONT_W; ++col) {
                    bool on = (bits & (1u << (15 - col))) != 0;
                    c->drawPixel((int16_t)(cx + col),
                                 (int16_t)(gy + row), on ? fg : bg);
                }
            }
            cx = (int16_t)(cx + KRFONT_W);
        }
        text += len;
    }
    return w;
}

uint16_t display_draw_text(int16_t x, int16_t y, const char *text,
                           display_font_t font, uint16_t fg, uint16_t bg,
                           display_datum_t datum)
{
    if (!text || !*text) {
        return 0;
    }
    if (!s_inited) {
        return 0;
    }
    if (!display_owner_is_current()) {
        defer_op(DOP_TEXT, x, y, 0, 0, fg, bg, (uint8_t)font, (uint8_t)datum, 0, text);
        return 0;
    }
    if (text_has_wide(text)) {
        uint16_t w = draw_mixed(x, y, text, font, fg, bg, datum);
        /* 같은 근사 영역을 dirty 로 표시 */
        int16_t tx = x, ty = y;
        int16_t fh = (int16_t)display_font_height(font);
        int16_t th = (fh > KRFONT_H) ? fh : KRFONT_H;
        switch (datum) {
        case DISPLAY_DATUM_TC: tx = (int16_t)(x - w / 2); ty = y; break;
        case DISPLAY_DATUM_TR: tx = (int16_t)(x - w);     ty = y; break;
        case DISPLAY_DATUM_ML: tx = x;          ty = (int16_t)(y - th / 2); break;
        case DISPLAY_DATUM_MC: tx = (int16_t)(x - w / 2); ty = (int16_t)(y - th / 2); break;
        case DISPLAY_DATUM_MR: tx = (int16_t)(x - w);     ty = (int16_t)(y - th / 2); break;
        case DISPLAY_DATUM_BL: tx = x;          ty = (int16_t)(y - th); break;
        case DISPLAY_DATUM_BC: tx = (int16_t)(x - w / 2); ty = (int16_t)(y - th); break;
        case DISPLAY_DATUM_BR: tx = (int16_t)(x - w);     ty = (int16_t)(y - th); break;
        case DISPLAY_DATUM_TL: break;
        }
        display_mark_dirty(tx, ty, w, (uint16_t)th);
        return w;
    }
    lgfx::LovyanGFX *c = canvas();
    const lgfx::IFont *f = font_of(font);
    c->setFont(f);
    c->setTextColor(fg, bg);
    c->setTextDatum(datum_of(datum));
    c->drawString(text, x, y);
    uint16_t w = (uint16_t)c->textWidth(text);
    int16_t th = (int16_t)c->fontHeight();
    /* 대략적인 텍스트 영역 dirty 표시 */
    int16_t tx = x, ty = y;
    switch (datum) {
    case DISPLAY_DATUM_TC: tx = (int16_t)(x - w / 2); ty = y; break;
    case DISPLAY_DATUM_TR: tx = (int16_t)(x - w);     ty = y; break;
    case DISPLAY_DATUM_ML: tx = x;          ty = (int16_t)(y - th / 2); break;
    case DISPLAY_DATUM_MC: tx = (int16_t)(x - w / 2); ty = (int16_t)(y - th / 2); break;
    case DISPLAY_DATUM_MR: tx = (int16_t)(x - w);     ty = (int16_t)(y - th / 2); break;
    case DISPLAY_DATUM_BL: tx = x;          ty = (int16_t)(y - th); break;
    case DISPLAY_DATUM_BC: tx = (int16_t)(x - w / 2); ty = (int16_t)(y - th); break;
    case DISPLAY_DATUM_BR: tx = (int16_t)(x - w);     ty = (int16_t)(y - th); break;
    case DISPLAY_DATUM_TL: break;
    }
    display_mark_dirty(tx, ty, w, (uint16_t)th);
    return w;
}

uint16_t display_text_width(const char *text, display_font_t font)
{
    return display_text_width_scaled(text, font, 1);
}

/* ---- 텍스트 폭 캐시 -------------------------------------------------------
 * 같은 문자열·폰트를 매 프레임 다시 측정하지 않는다. 폰트는 바뀌지 않으므로
 * (문자열, 폰트, 배율) 키로 폭만 기억한다. 짧은 문자열만 캐시한다.
 */
#define WCACHE_SLOTS 32
#define WCACHE_TEXT  24

typedef struct {
    uint16_t key;      /* font | scale << 8 | pct flag */
    uint16_t len;
    uint16_t width;
    char     text[WCACHE_TEXT];
} width_cache_t;

static width_cache_t s_wcache[WCACHE_SLOTS];
static uint32_t s_wcache_hit, s_wcache_miss;

static uint16_t wcache_hash(const char *s)
{
    uint32_t h = 5381;
    while (*s) {
        h = h * 33u + (uint8_t)*s++;
    }
    return (uint16_t)(h ^ (h >> 16));
}

static bool wcache_get(uint16_t key, const char *text, uint16_t *w)
{
    size_t n = strlen(text);
    if (n == 0 || n >= WCACHE_TEXT) {
        return false;
    }
    width_cache_t *e = &s_wcache[wcache_hash(text) % WCACHE_SLOTS];
    if (e->key == key && e->len == n && memcmp(e->text, text, n) == 0) {
        *w = e->width;
        ++s_wcache_hit;
        return true;
    }
    return false;
}

static void wcache_put(uint16_t key, const char *text, uint16_t w)
{
    size_t n = strlen(text);
    if (n == 0 || n >= WCACHE_TEXT) {
        return;
    }
    width_cache_t *e = &s_wcache[wcache_hash(text) % WCACHE_SLOTS];
    e->key = key;
    e->len = (uint16_t)n;
    e->width = w;
    memcpy(e->text, text, n);
    e->text[n] = '\0';
    ++s_wcache_miss;
}

void display_text_width_stats(uint32_t *hits, uint32_t *misses)
{
    if (hits) *hits = s_wcache_hit;
    if (misses) *misses = s_wcache_miss;
}

uint16_t display_draw_text_scaled(int16_t x, int16_t y, const char *text,
                                  display_font_t font, uint16_t fg, uint16_t bg,
                                  display_datum_t datum, uint8_t scale)
{
    if (!text || !*text || !s_inited) {
        return 0;
    }
    if (scale < 1) {
        scale = 1;
    }
    if (!display_owner_is_current()) {
        defer_op(DOP_TEXT_SCALED, x, y, 0, 0, fg, bg, (uint8_t)font,
                 (uint8_t)datum, scale, text);
        return 0;
    }
    lgfx::LovyanGFX *c = canvas();
    const lgfx::IFont *f = font_of(font);
    c->setFont(f);
    c->setTextSize(scale);
    c->setTextColor(fg, bg);
    c->setTextDatum(datum_of(datum));
    c->drawString(text, x, y);
    uint16_t w = (uint16_t)c->textWidth(text);
    int16_t th = (int16_t)c->fontHeight();
    c->setTextSize(1);

    int16_t tx = x, ty = y;
    switch (datum) {
    case DISPLAY_DATUM_TC: tx = (int16_t)(x - w / 2); ty = y; break;
    case DISPLAY_DATUM_TR: tx = (int16_t)(x - w);     ty = y; break;
    case DISPLAY_DATUM_ML: tx = x;          ty = (int16_t)(y - th / 2); break;
    case DISPLAY_DATUM_MC: tx = (int16_t)(x - w / 2); ty = (int16_t)(y - th / 2); break;
    case DISPLAY_DATUM_MR: tx = (int16_t)(x - w);     ty = (int16_t)(y - th / 2); break;
    case DISPLAY_DATUM_BL: tx = x;          ty = (int16_t)(y - th); break;
    case DISPLAY_DATUM_BC: tx = (int16_t)(x - w / 2); ty = (int16_t)(y - th); break;
    case DISPLAY_DATUM_BR: tx = (int16_t)(x - w);     ty = (int16_t)(y - th); break;
    case DISPLAY_DATUM_TL: break;
    }
    display_mark_dirty(tx, ty, w, (uint16_t)th);
    return w;
}

uint16_t display_text_width_scaled(const char *text, display_font_t font,
                                   uint8_t scale)
{
    if (!text || !*text || !s_inited) {
        return 0;
    }
    if (scale < 1) {
        scale = 1;
    }
    uint16_t key = (uint16_t)((uint16_t)font | ((uint16_t)scale << 8));
    uint16_t w;
    if (wcache_get(key, text, &w)) {
        return w;
    }
    lgfx::LovyanGFX *c = canvas();
    c->setFont(font_of(font));
    if (text_has_wide(text)) {
        w = mixed_width(c, text);
        if (scale > 1) {
            w = (uint16_t)(w * scale);
        }
    } else {
        c->setTextSize(scale);
        w = (uint16_t)c->textWidth(text);
        c->setTextSize(1);
    }
    wcache_put(key, text, w);
    return w;
}

uint16_t display_draw_text_pct(int16_t x, int16_t y, const char *text,
                               display_font_t font, uint16_t fg, uint16_t bg,
                               display_datum_t datum, uint16_t pct)
{
    if (!text || !*text || !s_inited) {
        return 0;
    }
    if (!display_owner_is_current()) {
        defer_op(DOP_TEXT_PCT, x, y, 0, 0, fg, bg, (uint8_t)font,
                 (uint8_t)datum, pct, text);
        return 0;
    }
    uint8_t scale = pct_scale(pct);
    lgfx::LovyanGFX *c = canvas();
    c->setFont(font_of(font));
    c->setTextSize(scale);
    c->setTextColor(fg, bg);
    c->setTextDatum(datum_of(datum));
    c->drawString(text, x, y);
    uint16_t w = (uint16_t)c->textWidth(text);
    int16_t th = (int16_t)c->fontHeight();
    c->setTextSize(1);

    int16_t tx = x, ty = y;
    switch (datum) {
    case DISPLAY_DATUM_TC: tx = (int16_t)(x - w / 2); ty = y; break;
    case DISPLAY_DATUM_TR: tx = (int16_t)(x - w);     ty = y; break;
    case DISPLAY_DATUM_ML: tx = x;          ty = (int16_t)(y - th / 2); break;
    case DISPLAY_DATUM_MC: tx = (int16_t)(x - w / 2); ty = (int16_t)(y - th / 2); break;
    case DISPLAY_DATUM_MR: tx = (int16_t)(x - w);     ty = (int16_t)(y - th / 2); break;
    case DISPLAY_DATUM_BL: tx = x;          ty = (int16_t)(y - th); break;
    case DISPLAY_DATUM_BC: tx = (int16_t)(x - w / 2); ty = (int16_t)(y - th); break;
    case DISPLAY_DATUM_BR: tx = (int16_t)(x - w);     ty = (int16_t)(y - th); break;
    case DISPLAY_DATUM_TL: break;
    }
    display_mark_dirty(tx, ty, w, (uint16_t)th);
    return w;
}

uint16_t display_text_width_pct(const char *text, display_font_t font,
                                uint16_t pct)
{
    if (!text || !*text || !s_inited) {
        return 0;
    }
    uint8_t scale = pct_scale(pct);
    uint16_t key = (uint16_t)((uint16_t)font | ((uint16_t)scale << 8) | 0x8000u);
    uint16_t w;
    if (wcache_get(key, text, &w)) {
        return w;
    }
    lgfx::LovyanGFX *c = canvas();
    c->setFont(font_of(font));
    if (text_has_wide(text)) {
        w = mixed_width(c, text);
        if (scale > 1) {
            w = (uint16_t)(w * scale);
        }
    } else {
        c->setTextSize(scale);
        w = (uint16_t)c->textWidth(text);
        c->setTextSize(1);
    }
    wcache_put(key, text, w);
    return w;
}

uint16_t display_font_height(display_font_t font)
{
    if (!s_inited) {
        return 0;
    }
    lgfx::LovyanGFX *c = canvas();
    c->setFont(font_of(font));
    return (uint16_t)c->fontHeight();
}

esp_err_t display_set_backlight_level(uint8_t percent)
{
    return backlight_level(percent);
}

esp_err_t display_set_backlight(bool on)
{
    return backlight_level(on ? 100 : 0);
}
