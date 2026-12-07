/****************************************************************************
 * boards/xtensa/esp32s3/ats-mini/include/ats_mini_pins.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 *
 * ATS-Mini (ESP32-S3 N16R8 + SI4732 + ST7789 8080 병렬) 핀 맵.
 * miniradio `main/board.h`와 esp32-si4732 공식 하드웨어 문서
 * (https://esp32-si4732.github.io/ats-mini/hardware.html)를 그대로 따른다.
 * 보드 초기화와 애플리케이션 드라이버가 모두 이 파일 하나를 본다.
 ****************************************************************************/

#ifndef __BOARDS_XTENSA_ESP32S3_ATS_MINI_INCLUDE_ATS_MINI_PINS_H
#define __BOARDS_XTENSA_ESP32S3_ATS_MINI_INCLUDE_ATS_MINI_PINS_H

/* ---- 전원 제어 ---------------------------------------------------------- */

#define ATS_PIN_RADIO_EN      15   /* 1 = SI4732용 LDO 인가 */
#define ATS_PIN_AMP_EN        10   /* 1 = NS4160 오디오 앰프 인가 */
#define ATS_PIN_AUDIO_MUTE     3   /* 1 = L/R 음소거 */
#define ATS_PIN_VBAT_ADC       4   /* 배터리 전압 (ADC1_CH3, 1:1 분압) */

/* ---- SI4732 (I²C0) ------------------------------------------------------ */

#define ATS_PIN_I2C_SCL       17
#define ATS_PIN_I2C_SDA       18
#define ATS_PIN_SI4732_RESET  16   /* active low */
#define ATS_I2C_ADDR          0x11 /* SEN=LOW */

/* ---- ST7789 (8080 병렬 8비트) -------------------------------------------
 * 실 패널은 170x320 세로 패널을 MADCTL = MV|MY 로 눕혀 320x170으로 쓴다.
 * CASET/RASET 보정값 35는 패널 유리 안쪽 여백이다.
 */

#define ATS_PIN_LCD_RST        5
#define ATS_PIN_LCD_CS         6
#define ATS_PIN_LCD_DC         7
#define ATS_PIN_LCD_WR         8
#define ATS_PIN_LCD_RD         9
#define ATS_PIN_LCD_BL        38

#define ATS_PIN_LCD_D0        39
#define ATS_PIN_LCD_D1        40
#define ATS_PIN_LCD_D2        41
#define ATS_PIN_LCD_D3        42
#define ATS_PIN_LCD_D4        45
#define ATS_PIN_LCD_D5        46
#define ATS_PIN_LCD_D6        47
#define ATS_PIN_LCD_D7        48

#define ATS_LCD_WIDTH        320
#define ATS_LCD_HEIGHT       170
#define ATS_LCD_GAP_X          0   /* CASET 보정 */
#define ATS_LCD_GAP_Y         35   /* RASET 보정 */

/* ---- EC11 로터리 엔코더 ------------------------------------------------- */

#define ATS_PIN_ENC_A          2
#define ATS_PIN_ENC_B          1
#define ATS_PIN_ENC_SW        21   /* active low, 내부 풀업 */

#endif /* __BOARDS_XTENSA_ESP32S3_ATS_MINI_INCLUDE_ATS_MINI_PINS_H */
