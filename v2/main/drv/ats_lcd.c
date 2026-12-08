/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 *
 * ST7789 8080 병렬 드라이버 (ESP-IDF). 핀은 board.h, GPIO 레지스터 주소는
 * ESP32-S3 TRM(GPIO 0x60004000) 기준이다. 초기화 때 핀을 직접 출력으로 잡는다.
 */

#include <stdint.h>
#include <string.h>
#include <unistd.h>

#include "driver/gpio.h"
#include "esp_rom_sys.h"

#include "board.h"

#include "ats_lcd.h"

/* ---- GPIO 레지스터 ---- */

#define GPIO_REG(a)  (*(volatile uint32_t *)(a))

#define GPIO_OUT_W1TS   0x60004008u
#define GPIO_OUT_W1TC   0x6000400Cu
#define GPIO_OUT1_W1TS  0x60004014u
#define GPIO_OUT1_W1TC  0x60004018u

static inline void gpio_set(uint32_t mask)
{
  GPIO_REG(GPIO_OUT_W1TS) = mask;
}

static inline void gpio_clr(uint32_t mask)
{
  GPIO_REG(GPIO_OUT_W1TC) = mask;
}

static inline void gpio1_set(uint32_t mask)
{
  GPIO_REG(GPIO_OUT1_W1TS) = mask;
}

static inline void gpio1_clr(uint32_t mask)
{
  GPIO_REG(GPIO_OUT1_W1TC) = mask;
}

/* ---- 핀 비트 마스크 ---- */

#define BIT(p)          (1u << ((p) & 31))
#define M_RST           BIT(ATS_PIN_LCD_RST)
#define M_CS            BIT(ATS_PIN_LCD_CS)
#define M_DC            BIT(ATS_PIN_LCD_DC)
#define M_WR            BIT(ATS_PIN_LCD_WR)

/* 데이터 핀은 GPIO 0..31 뱅크와 32..53 뱅크에 나뉘어 있다 */
static uint32_t g_ds[256];   /* 뱅크0 set 마스크 */
static uint32_t g_dc[256];   /* 뱅크0 clear 마스크 */
static uint32_t g_d1s[256];  /* 뱅크1 set */
static uint32_t g_d1c[256];  /* 뱅크1 clear */
static int      g_ready;

static void build_tables(void)
{
  static const uint8_t data_pins[8] =
  {
    ATS_PIN_LCD_D0, ATS_PIN_LCD_D1, ATS_PIN_LCD_D2, ATS_PIN_LCD_D3,
    ATS_PIN_LCD_D4, ATS_PIN_LCD_D5, ATS_PIN_LCD_D6, ATS_PIN_LCD_D7
  };

  int v;
  int i;

  for (v = 0; v < 256; v++)
    {
      uint32_t s0 = 0, c0 = 0, s1 = 0, c1 = 0;

      for (i = 0; i < 8; i++)
        {
          uint32_t m = 1u << (data_pins[i] & 31);

          if (v & (1 << i))
            {
              if (data_pins[i] < 32) s0 |= m;
              else                   s1 |= m;
            }
          else
            {
              if (data_pins[i] < 32) c0 |= m;
              else                   c1 |= m;
            }
        }

      g_ds[v] = s0;
      g_dc[v] = c0;
      g_d1s[v] = s1;
      g_d1c[v] = c1;
    }

  g_ready = 1;
}

/* ---- 저수준 전송 ---- */

static inline void wr_low(void)  { gpio_clr(M_WR); }
static inline void wr_high(void) { gpio_set(M_WR); }

/* ST7789 쓰기 펄스 최소 폭(약 15 ns)을 지키도록 WR low 사이에 nop을 둔다.
 * 240 MHz에서 GPIO 레지스터 쓰기 두 번만으로는 펄스가 너무 짧아질 수 있다. */

static inline void wr_pulse(void)
{
  wr_low();
  __asm__ volatile("nop; nop;");
  wr_high();
}

static void bus_write(uint8_t v)
{
  /* clear 먼저, set 다음: 중간 상태에서 데이터가 바뀌어도 WR가 낮으므로 무해 */
  gpio_clr(g_dc[v]);
  gpio1_clr(g_d1c[v]);
  gpio_set(g_ds[v]);
  gpio1_set(g_d1s[v]);
  wr_pulse();
}

static void lcd_cmd(uint8_t c)
{
  gpio_clr(M_DC);
  gpio_clr(M_CS);
  bus_write(c);
  gpio_set(M_CS);
}

static void lcd_data(uint8_t d)
{
  gpio_set(M_DC);
  gpio_clr(M_CS);
  bus_write(d);
  gpio_set(M_CS);
}

static void lcd_cmd_data(uint8_t c, const uint8_t *d, int n)
{
  int i;

  gpio_clr(M_DC);
  gpio_clr(M_CS);
  bus_write(c);

  gpio_set(M_DC);

  for (i = 0; i < n; i++)
    {
      bus_write(d[i]);
    }

  gpio_set(M_CS);
}

static void lcd_window(int x, int y, int w, int h)
{
  uint8_t c[4];
  int xs = x + ATS_LCD_GAP_X;
  int ys = y + ATS_LCD_GAP_Y;
  int xe = xs + w - 1;
  int ye = ys + h - 1;

  c[0] = (uint8_t)(xs >> 8);
  c[1] = (uint8_t)(xs & 0xFF);
  c[2] = (uint8_t)(xe >> 8);
  c[3] = (uint8_t)(xe & 0xFF);
  lcd_cmd_data(0x2A, c, 4);

  c[0] = (uint8_t)(ys >> 8);
  c[1] = (uint8_t)(ys & 0xFF);
  c[2] = (uint8_t)(ye >> 8);
  c[3] = (uint8_t)(ye & 0xFF);
  lcd_cmd_data(0x2B, c, 4);

  lcd_cmd(0x2C);
}

/* ---- 초기화 ---- */

static void lcd_gpio_init(void)
{
  static const int outs[] =
  {
    ATS_PIN_LCD_RST, ATS_PIN_LCD_CS, ATS_PIN_LCD_DC, ATS_PIN_LCD_WR,
    ATS_PIN_LCD_RD,
    ATS_PIN_LCD_D0, ATS_PIN_LCD_D1, ATS_PIN_LCD_D2, ATS_PIN_LCD_D3,
    ATS_PIN_LCD_D4, ATS_PIN_LCD_D5, ATS_PIN_LCD_D6, ATS_PIN_LCD_D7,
  };

  for (unsigned i = 0; i < sizeof(outs) / sizeof(outs[0]); i++)
    {
      gpio_config_t c =
      {
        .pin_bit_mask = 1ULL << outs[i],
        .mode         = GPIO_MODE_OUTPUT,
        .pull_up_en   = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
      };
      gpio_config(&c);
      gpio_set_level(outs[i], 0);
    }

  gpio_set_level(ATS_PIN_LCD_CS, 1);
  gpio_set_level(ATS_PIN_LCD_RD, 1);
}

void ats_lcd_init(void)
{
  static const uint8_t porctrl[] = { 0x0B, 0x0B, 0x00, 0x33, 0x33 };
  static const uint8_t pwctrl1a[] = { 0xA7 };
  static const uint8_t pwctrl1b[] = { 0xA4, 0xA1 };
  static const uint8_t pgamma[] =
  {
    0xF0, 0x05, 0x0A, 0x06, 0x06, 0x03, 0x2B,
    0x32, 0x43, 0x36, 0x11, 0x10, 0x2B, 0x32
  };
  static const uint8_t ngamma[] =
  {
    0xF0, 0x08, 0x0C, 0x0B, 0x09, 0x24, 0x2B,
    0x22, 0x43, 0x38, 0x15, 0x16, 0x2F, 0x37
  };

  if (!g_ready)
    {
      build_tables();
    }

  lcd_gpio_init();

  /* 리셋: RESET 로우 10ms */

  gpio_clr(M_RST);
  usleep(10000);
  gpio_set(M_RST);
  usleep(120000);

  lcd_cmd(0x01);                 /* SWRESET */
  usleep(150000);

  lcd_cmd(0x11);                 /* SLPOUT */
  usleep(120000);

  lcd_cmd(0x36);                 /* MADCTL: MV|MY = 가로 320x170 */
  lcd_data(0xA0);

  lcd_cmd(0x3A);                 /* COLMOD: 16bit */
  lcd_data(0x55);

  lcd_cmd_data(0xB2, porctrl, sizeof(porctrl));
  lcd_cmd(0xB7); lcd_data(0x75);                 /* GCTRL */
  lcd_cmd(0xBB); lcd_data(0x28);                 /* VCOMS */
  lcd_cmd(0xC0); lcd_data(0x2C);                 /* LCMCTRL */
  lcd_cmd(0xC2); lcd_data(0x01);                 /* VDVVRHEN */
  lcd_cmd(0xC3); lcd_data(0x1F);                 /* VRHS */
  lcd_cmd(0xC6); lcd_data(0x13);                 /* FRCTR2 */
  lcd_cmd_data(0xD0, pwctrl1a, sizeof(pwctrl1a));
  lcd_cmd_data(0xD0, pwctrl1b, sizeof(pwctrl1b));
  lcd_cmd(0xD6); lcd_data(0xA1);                 /* MIPI: RGB 5-6-5 */
  lcd_cmd_data(0xE0, pgamma, sizeof(pgamma));
  lcd_cmd_data(0xE1, ngamma, sizeof(ngamma));
  lcd_cmd(0x21);                 /* INVON (IPS 패널 극성) */
  lcd_cmd(0x13);                 /* NORON */
  lcd_cmd(0x29);                 /* DISPON */
  usleep(20000);
}

void ats_lcd_fill(uint16_t color)
{
  int y;

  lcd_window(0, 0, ATS_LCD_WIDTH, ATS_LCD_HEIGHT);
  gpio_set(M_DC);
  gpio_clr(M_CS);

  for (y = 0; y < ATS_LCD_WIDTH * ATS_LCD_HEIGHT; y++)
    {
      bus_write((uint8_t)(color >> 8));
      bus_write((uint8_t)(color & 0xFF));
    }

  gpio_set(M_CS);
}

void ats_lcd_flush(int x, int y, int w, int h, const uint16_t *px, int stride)
{
  int row, col;

  if (w <= 0 || h <= 0)
    {
      return;
    }

  lcd_window(x, y, w, h);
  gpio_set(M_DC);
  gpio_clr(M_CS);

  for (row = 0; row < h; row++)
    {
      const uint16_t *src = px + (size_t)row * (size_t)stride;

      for (col = 0; col < w; col++)
        {
          uint16_t v = src[col];

          bus_write((uint8_t)(v >> 8));
          bus_write((uint8_t)(v & 0xFF));
        }
    }

  gpio_set(M_CS);
}
