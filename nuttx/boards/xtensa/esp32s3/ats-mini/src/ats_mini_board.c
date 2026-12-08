/****************************************************************************
 * boards/xtensa/esp32s3/ats-mini/src/ats_mini_board.c
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 *
 * 애플리케이션에 노출하는 보드 서비스 구현:
 *   - 전원 계통 GPIO (SI4732 LDO / 앰프 / 음소거)
 *   - 백라이트 PWM
 *   - 배터리 ADC
 *   - 엔코더 원시 핀
 *   - 설정 저장용 플래시 MTD 파티션
 ****************************************************************************/

#include <nuttx/config.h>

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <string.h>
#include <syslog.h>
#include <unistd.h>
#include <sys/ioctl.h>

#include <nuttx/analog/adc.h>
#include <nuttx/analog/ioctl.h>
#include <nuttx/fs/fs.h>
#include <nuttx/i2c/i2c_master.h>
#include <nuttx/mtd/mtd.h>
#include <nuttx/timers/pwm.h>

#include <arch/board/ats_mini_pins.h>

#include "esp_gpio.h"
#include "esp32s3_spiflash_mtd.h"

#include "ats_mini.h"
#include <arch/board/ats_mini_board.h>

extern struct pwm_lowerhalf_s *g_ats_bl_pwm;
extern struct i2c_master_s *g_ats_i2c;

static struct mtd_dev_s *g_cfg_mtd;
static int g_adc_fd = -1;

/* ---- 전원 ---- */

void ats_mini_radio_power(bool on)
{
  esp_gpiowrite(ATS_PIN_RADIO_EN, on ? 1 : 0);
}

void ats_mini_si_reset(void)
{
  esp_gpiowrite(ATS_PIN_SI4732_RESET, 0);
  usleep(10000);
  esp_gpiowrite(ATS_PIN_SI4732_RESET, 1);
  usleep(10000);
}

void ats_mini_amp_enable(bool on)
{
  esp_gpiowrite(ATS_PIN_AMP_EN, on ? 1 : 0);
}

void ats_mini_audio_mute(bool mute)
{
  esp_gpiowrite(ATS_PIN_AUDIO_MUTE, mute ? 1 : 0);
}

/* ---- 백라이트 ---- */

void ats_mini_backlight(uint8_t percent)
{
  struct pwm_info_s info;

  if (percent > 100)
    {
      percent = 100;
    }

  if (g_ats_bl_pwm != NULL)
    {
      memset(&info, 0, sizeof(info));
      info.frequency = 20000;

      /* NuttX 최신 PWM은 채널 배열을 쓴다: 채널 1번(첫 채널)만 사용 */

      info.channels[0].channel = 1;
      info.channels[0].duty = (ub16_t)((uint32_t)percent * 65535u / 100u);

      if (g_ats_bl_pwm->ops != NULL &&
          g_ats_bl_pwm->ops->start(g_ats_bl_pwm, &info) == 0)
        {
          return;
        }
    }

  /* PWM을 못 쓰면 GPIO38을 그냥 켜고 끈다(백라이트가 꺼진 채로 두지 않는다) */

  esp_configgpio(ATS_PIN_LCD_BL, OUTPUT);
  esp_gpiowrite(ATS_PIN_LCD_BL, percent > 0 ? 1 : 0);
}

/* ---- 배터리 ---- */

int ats_mini_battery_mv(void)
{
  if (g_adc_fd < 0)
    {
#ifdef CONFIG_ADC
      g_adc_fd = open("/dev/adc0", O_RDONLY | O_CLOEXEC);
#endif
      if (g_adc_fd < 0)
        {
          return 0;
        }
    }

#ifdef CONFIG_ADC
  struct adc_msg_s sample;

  if (ioctl(g_adc_fd, ANIOC_TRIGGER, 0) < 0)
    {
      return 0;
    }

  if (read(g_adc_fd, &sample, sizeof(sample)) != sizeof(sample))
    {
      return 0;
    }

  /* 1:1 분압 + 12 dB 감쇠 기준. 실측에 맞춰 mr_cfg.batt_cal로 보정한다. */

  return sample.am_data * 3300 / 4095 * 2;
#else
  return 0;
#endif
}

/* ---- 엔코더 원시 핀 ---- */

uint8_t ats_mini_enc_pins(void)
{
  uint8_t v = 0;

  if (esp_gpioread(ATS_PIN_ENC_A))
    {
      v |= 1;
    }

  if (esp_gpioread(ATS_PIN_ENC_B))
    {
      v |= 2;
    }

  /* 버튼은 active low + 내부 풀업 */

  if (!esp_gpioread(ATS_PIN_ENC_SW))
    {
      v |= 4;
    }

  return v;
}

void ats_mini_power_off(void)
{
  ats_mini_audio_mute(true);
  ats_mini_backlight(0);
  ats_mini_amp_enable(false);
  ats_mini_radio_power(false);
}

/* ---- 설정 저장 (플래시 MTD 파티션) ---- */

int ats_mini_nv_init(void)
{
  g_cfg_mtd = esp32s3_spiflash_alloc_mtdpart(CONFIG_ATS_MINI_CFG_OFFSET,
                                            CONFIG_ATS_MINI_CFG_SIZE, false);
  if (g_cfg_mtd == NULL)
    {
      return -ENODEV;
    }

  return 0;
}

int ats_mini_nv_read(void *buf, size_t len)
{
  ssize_t n;

  if (g_cfg_mtd == NULL)
    {
      return -ENODEV;
    }

  n = g_cfg_mtd->read(g_cfg_mtd, 0, len, (uint8_t *)buf);
  return (n == (ssize_t)len) ? 0 : -EIO;
}

int ats_mini_nv_write(const void *buf, size_t len)
{
  ssize_t n;
  int ret;

  if (g_cfg_mtd == NULL)
    {
      return -ENODEV;
    }

  /* 1블록(4 KiB) 지우고 앞부분만 쓴다. 설정 저장은 드물게 일어난다. */

  ret = g_cfg_mtd->erase(g_cfg_mtd, 0, 1);
  if (ret < 0)
    {
      return ret;
    }

  n = g_cfg_mtd->write(g_cfg_mtd, 0, len, (const uint8_t *)buf);
  return (n == (ssize_t)len) ? 0 : -EIO;
}

/* ---- /flash 파일시스템 파티션 ---- */

int ats_mini_fs_init(void)
{
#ifdef CONFIG_MTD_SMART
  struct mtd_dev_s *mtd;

  mtd = esp32s3_spiflash_alloc_mtdpart(CONFIG_ATS_MINI_FLASH_OFFSET,
                                      CONFIG_ATS_MINI_FLASH_SIZE, false);
  if (mtd == NULL)
    {
      return -ENODEV;
    }

  /* SMARTFS는 이 블록 장치를 /dev/smart0 으로 쓴다 */

  if (smart_initialize(0, mtd, NULL) < 0)
    {
      return -ENODEV;
    }

  return 0;
#else
  return -ENOSYS;
#endif
}

/* ---- Root 전용 GPIO / I²C (Lua 확장 모듈) ---- */

int ats_mini_gpio_config(int pin, int mode)
{
  if (pin < 0 || pin > 48)
    {
      return -EINVAL;
    }

  switch (mode)
    {
      case ATS_GPIO_IN:
        return esp_configgpio(pin, INPUT) < 0 ? -EIO : 0;

      case ATS_GPIO_OUT:
        return esp_configgpio(pin, OUTPUT) < 0 ? -EIO : 0;

      case ATS_GPIO_PULLUP:
        return esp_configgpio(pin, INPUT_PULLUP) < 0 ? -EIO : 0;

      default:
        return -EINVAL;
    }
}

int ats_mini_gpio_read_pin(int pin)
{
  if (pin < 0 || pin > 48)
    {
      return -EINVAL;
    }

  return esp_gpioread(pin) ? 1 : 0;
}

int ats_mini_gpio_write_pin(int pin, int value)
{
  if (pin < 0 || pin > 48)
    {
      return -EINVAL;
    }

  esp_gpiowrite(pin, value ? 1 : 0);
  return 0;
}

int ats_mini_i2c_xfer(uint8_t addr, const void *wr, size_t wrlen,
                      void *rd, size_t rdlen)
{
#ifdef CONFIG_I2C
  struct i2c_msg_s msg[2];
  int nmsg = 0;
  int ret;

  if (g_ats_i2c == NULL)
    {
      return -ENODEV;
    }

  if (wr != NULL && wrlen > 0)
    {
      msg[nmsg].frequency = 100000;
      msg[nmsg].addr      = addr;
      msg[nmsg].flags     = 0;
      msg[nmsg].buffer    = (uint8_t *)wr;
      msg[nmsg].length    = (ssize_t)wrlen;
      nmsg++;
    }

  if (rd != NULL && rdlen > 0)
    {
      msg[nmsg].frequency = 100000;
      msg[nmsg].addr      = addr;
      msg[nmsg].flags     = I2C_M_READ;
      msg[nmsg].buffer    = (uint8_t *)rd;
      msg[nmsg].length    = (ssize_t)rdlen;
      nmsg++;
    }

  if (nmsg == 0)
    {
      return 0;
    }

  ret = g_ats_i2c->ops->transfer(g_ats_i2c, msg, nmsg);
  return ret;
#else
  (void)addr; (void)wr; (void)wrlen; (void)rd; (void)rdlen;
  return -ENOSYS;
#endif
}
