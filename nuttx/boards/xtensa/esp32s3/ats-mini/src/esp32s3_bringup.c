/****************************************************************************
 * boards/xtensa/esp32s3/ats-mini/src/esp32s3_bringup.c
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 *
 * ATS-Mini 보드 초기화. 여기서 하는 일:
 *   - 전원 계통(SI4732 LDO, NS4160 앰프, 음소거)을 안전한 기본값으로
 *   - LCD 8080 버스 12핀을 GPIO 출력으로
 *   - EC11 엔코더를 NuttX PCNT(QE) 드라이버로 (/dev/qe0)
 *   - SI4732 I²C 버스를 /dev/i2c0 으로
 *   - 배터리 ADC를 /dev/adc0 으로 (ADC1 채널 3 = GPIO4)
 *   - 백라이트를 LEDC PWM(/dev/pwm0, 20 kHz)으로
 *   - 설정 저장용 플래시 MTD 파티션
 ****************************************************************************/

#include <nuttx/config.h>

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <syslog.h>

#include <nuttx/i2c/i2c_master.h>
#include <nuttx/timers/pwm.h>

#include <arch/board/ats_mini_pins.h>
#include <arch/board/ats_mini_board.h>
#include <arch/board/board.h>

#include "esp_gpio.h"
#include "esp_ledc.h"
#include "esp32s3_i2c.h"
#include "esp32s3_board_pcnt.h"
#include "esp32s3_board_adc.h"

#include "ats_mini.h"

struct pwm_lowerhalf_s *g_ats_bl_pwm;
struct i2c_master_s *g_ats_i2c;

/****************************************************************************
 * Name: ats_mini_lcd_pins_init
 *
 * Description:
 *   LCD 8080 버스 핀을 GPIO 출력으로 설정한다. 데이터 전송은
 *   애플리케이션이 GPIO 레지스터를 직접 두드려 처리한다.
 ****************************************************************************/

void ats_mini_lcd_pins_init(void)
{
  static const int out_pins[] =
  {
    ATS_PIN_LCD_RST, ATS_PIN_LCD_CS, ATS_PIN_LCD_DC, ATS_PIN_LCD_WR,
    ATS_PIN_LCD_RD,
    ATS_PIN_LCD_D0, ATS_PIN_LCD_D1, ATS_PIN_LCD_D2, ATS_PIN_LCD_D3,
    ATS_PIN_LCD_D4, ATS_PIN_LCD_D5, ATS_PIN_LCD_D6, ATS_PIN_LCD_D7
  };

  unsigned i;

  for (i = 0; i < sizeof(out_pins) / sizeof(out_pins[0]); i++)
    {
      esp_configgpio(out_pins[i], OUTPUT);
    }

  /* CS/RST는 비활성(높음), RD는 항상 높음 */

  esp_gpiowrite(ATS_PIN_LCD_CS, 1);
  esp_gpiowrite(ATS_PIN_LCD_RST, 1);
  esp_gpiowrite(ATS_PIN_LCD_RD, 1);
  esp_gpiowrite(ATS_PIN_LCD_WR, 1);
  esp_gpiowrite(ATS_PIN_LCD_DC, 1);
}

/****************************************************************************
 * Name: ats_mini_power_pins_init
 ****************************************************************************/

static void ats_mini_power_pins_init(void)
{
  esp_configgpio(ATS_PIN_RADIO_EN, OUTPUT);
  esp_configgpio(ATS_PIN_AMP_EN, OUTPUT);
  esp_configgpio(ATS_PIN_AUDIO_MUTE, OUTPUT);

  /* 엔코더 버튼: 입력 + 내부 풀업(PCNT는 A/B만 설정한다) */

  esp_configgpio(ATS_PIN_ENC_SW, INPUT_PULLUP);

  esp_gpiowrite(ATS_PIN_RADIO_EN, 0);
  esp_gpiowrite(ATS_PIN_AMP_EN, 0);
  esp_gpiowrite(ATS_PIN_AUDIO_MUTE, 0);

  /* SI4732 RESET: 비활성(높음) */

  esp_configgpio(ATS_PIN_SI4732_RESET, OUTPUT);
  esp_gpiowrite(ATS_PIN_SI4732_RESET, 1);
}

/****************************************************************************
 * Name: ats_mini_i2c_init
 ****************************************************************************/

static int ats_mini_i2c_init(void)
{
  struct i2c_master_s *i2c;
  int ret;

  i2c = esp32s3_i2cbus_initialize(0);
  if (i2c == NULL)
    {
      syslog(LOG_ERR, "ats-mini: I2C0 init failed\n");
      return -ENODEV;
    }

  g_ats_i2c = i2c;

  ret = i2c_register(i2c, 0);
  if (ret < 0)
    {
      syslog(LOG_ERR, "ats-mini: i2c_register failed: %d\n", ret);
    }

  return ret;
}

/****************************************************************************
 * Name: ats_mini_pwm_init
 ****************************************************************************/

static int ats_mini_pwm_init(void)
{
  struct pwm_lowerhalf_s *pwm;
  int ret;

  pwm = esp_ledc_init(0);
  if (pwm == NULL)
    {
      syslog(LOG_ERR, "ats-mini: LEDC init failed\n");
      return -ENODEV;
    }

  g_ats_bl_pwm = pwm;

  /* LEDC 타이머·채널 설정과 GPIO38 매핑은 setup에서 일어난다. pwm_register도
   * setup을 부르지만, 여기서 한 번 명시적으로 성공을 확인해 둔다. */

  if (pwm->ops == NULL || pwm->ops->setup == NULL ||
      pwm->ops->setup(pwm) < 0)
    {
      syslog(LOG_WARNING, "ats-mini: LEDC setup failed, GPIO blink only\n");
      g_ats_bl_pwm = NULL;
    }

  ret = pwm_register("/dev/pwm0", pwm);
  if (ret < 0)
    {
      syslog(LOG_ERR, "ats-mini: pwm_register failed: %d\n", ret);
    }

  return ret;
}

/****************************************************************************
 * Name: ats_mini_bringup
 ****************************************************************************/

int ats_mini_bringup(void)
{
  int ret;

  ats_mini_power_pins_init();
  ats_mini_lcd_pins_init();

  ret = ats_mini_i2c_init();
  if (ret < 0)
    {
      syslog(LOG_ERR, "ats-mini: no I2C bus (%d)\n", ret);
    }

#ifdef CONFIG_ESP_PCNT_U0_QE
  ret = board_pcnt_initialize();
  if (ret < 0)
    {
      syslog(LOG_ERR, "ats-mini: PCNT init failed: %d\n", ret);
    }
#endif

#ifdef CONFIG_ESPRESSIF_ADC
  ret = board_adc_init();
  if (ret < 0)
    {
      syslog(LOG_ERR, "ats-mini: ADC init failed: %d\n", ret);
    }
#endif

  ret = ats_mini_pwm_init();
  if (ret < 0)
    {
      syslog(LOG_ERR, "ats-mini: no backlight PWM (%d)\n", ret);
    }

  ret = ats_mini_nv_init();
  if (ret < 0)
    {
      /* 저장 공간이 없어도 라디오는 동작한다 */
      syslog(LOG_WARNING, "ats-mini: settings flash unavailable\n");
    }

  ret = ats_mini_fs_init();
  if (ret < 0)
    {
      /* /flash(SMARTFS)가 없으면 애드온·파일 관리자만 꺼진다 */
      syslog(LOG_WARNING, "ats-mini: /flash partition unavailable\n");
    }

  return OK;
}
