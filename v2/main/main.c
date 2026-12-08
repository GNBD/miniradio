/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 *
 * miniradio v2 — ESP-IDF 시작점.
 *
 * 부팅 순서:
 *   1. 보드 GPIO/LEDC/ADC, 패널 초기화 + 백라이트
 *   2. 설정 로드(NVS, 없으면 기본값)
 *   3. SI4732 전원 인가와 I2C 연결
 *   4. /flash(littlefs) 마운트 + 애드온 + mrput
 *   5. Wi-Fi 시작(저장된 AP 자동 연결)
 *   6. 엔코더 폴링 루프 (2 ms)
 *
 * 콘솔은 USB-Serial/JTAG(USB-C) 115200. 부팅 로그와 mrput/mrls/mrdel이
 * 같은 포트에서 바로 동작한다.
 */
#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_system.h"
#include "nvs_flash.h"
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"

#include "board.h"
#include "i2c_bus.h"
#include "ats_lcd.h"
#include "ats_input.h"
#include "ats_si4732.h"
#include "mr_addon.h"
#include "mr_draw.h"
#include "mr_fs.h"
#include "mr_gfx.h"
#include "mr_lua.h"
#include "mr_radio.h"
#include "mr_store.h"
#include "mr_ui.h"
#include "mr_wifi.h"

static const char *TAG = "miniradio";

static void boot_screen(const char *l1, const char *l2, int progress)
{
  mr_draw_boot(l1, l2, progress);
  mr_ui_flush_all();
}

static void console_setup(void)
{
  /* USB-Serial/JTAG VFS: read()로 mrput 명령을 받는다.
   * RX는 인터럽트 드라이버로 받아 블로킹 read가 가능하게 한다.
   * (로그 출력은 ESP-IDF 콘솔 경로를 그대로 쓴다.) */
  usb_serial_jtag_driver_config_t cfg =
  {
    .tx_buffer_size = 256,
    .rx_buffer_size = 1024,
  };

  esp_err_t err = usb_serial_jtag_driver_install(&cfg);

  usb_serial_jtag_vfs_register();

  if (err == ESP_OK || err == ESP_ERR_INVALID_STATE)
    {
      usb_serial_jtag_vfs_use_driver();
    }

  usb_serial_jtag_vfs_set_rx_line_endings(ESP_LINE_ENDINGS_CR);
  usb_serial_jtag_vfs_set_tx_line_endings(ESP_LINE_ENDINGS_CRLF);
}

void app_main(void)
{
  ats_input_ev_t ev;
  uint32_t now;

  console_setup();

  ESP_LOGI(TAG, "miniradio v2 — ATS-Mini (ESP32-S3 N16R8)");
  ESP_LOGI(TAG, "boot: display init");

  esp_err_t nvs = nvs_flash_init();
  if (nvs == ESP_ERR_NVS_NO_FREE_PAGES || nvs == ESP_ERR_NVS_NEW_VERSION_FOUND) {
    nvs_flash_erase();
    nvs_flash_init();
  }

  if (board_init() != ESP_OK) {
    ESP_LOGE(TAG, "board init failed");
  }

  ats_lcd_init();
  mr_ui_init();

  ats_mini_backlight(50);
  boot_screen("miniradio v2", "ESP-IDF on ESP32-S3", 5);
  vTaskDelay(pdMS_TO_TICKS(120));

  if (!mr_store_load()) {
    mr_settings_defaults();
    ESP_LOGI(TAG, "boot: settings default");
  } else {
    ESP_LOGI(TAG, "boot: settings loaded (band %d, %lu Hz)",
             (int)mr_cfg.band, (unsigned long)mr_cfg.freq);
  }

  ats_mini_backlight(mr_cfg.brightness);
  boot_screen("miniradio v2", "SI4732 tuning...", 45);

  if (!mr_radio_open()) {
    ESP_LOGW(TAG, "boot: SI4732 not responding (check I2C/power)");
    boot_screen("SI4732", "not responding - check I2C", 100);
    vTaskDelay(pdMS_TO_TICKS(900));
  } else {
    ats_si_rev_t rev;

    if (ats_si_rev(&rev) == 0) {
      ESP_LOGI(TAG, "boot: SI4732 chip rev %d fw %d.%d", rev.chip_rev,
               rev.fw_major, rev.fw_minor);
    }

    ESP_LOGI(TAG, "boot: tuned %s %lu Hz", mr_band_name(),
             (unsigned long)mr_cfg.freq);
    boot_screen("miniradio v2", mr_band_name(), 75);
    vTaskDelay(pdMS_TO_TICKS(150));
  }

  ESP_LOGI(TAG, "boot: mounting /flash (littlefs)");

  if (mr_fs_mount()) {
    int n = mr_addon_scan();

    ESP_LOGI(TAG, "boot: /flash ready, %d addon(s)", n);

    boot_screen("miniradio v2", "add-ons ready", 90);
    mr_addon_boot_services();
    mr_put_start();
  } else {
    ESP_LOGW(TAG, "boot: WARNING /flash unavailable (add-ons disabled)");
  }

  boot_screen("miniradio v2", "Wi-Fi init", 95);
  if (!mr_wifi_init()) {
    ESP_LOGW(TAG, "boot: Wi-Fi init failed");
  }

  ESP_LOGI(TAG, "boot: encoder init");
  ats_input_init();

  boot_screen("miniradio v2", "ready", 100);
  vTaskDelay(pdMS_TO_TICKS(200));
  ESP_LOGI(TAG, "boot: ready");

  mr_gfx_dirty_all();

  for (;;) {
    now = mr_millis();

    ats_input_poll(&ev, now);

    if (ev.delta != 0) {
      mr_ui_encoder(ev.delta);
    }

    if (ev.click) {
      mr_ui_click();
    }

    if (ev.longpress) {
      mr_ui_longpress();
    }

    mr_ui_tick(now);

    vTaskDelay(pdMS_TO_TICKS(2));
  }
}
