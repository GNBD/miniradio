/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 */
#include "driver/i2c_master.h"
#include "esp_log.h"

#include "board.h"
#include "i2c_bus.h"

static const char *TAG = "i2c";

#define I2C_MAX_DEV 8

static i2c_master_bus_handle_t s_bus;
static struct {
    uint8_t addr;
    i2c_master_dev_handle_t dev;
} s_devs[I2C_MAX_DEV];
static int s_ndev;

esp_err_t i2c_bus_init(void)
{
    if (s_bus != NULL) {
        return ESP_OK;
    }

    i2c_master_bus_config_t cfg = {
        .i2c_port          = I2C_NUM_0,
        .sda_io_num        = ATS_PIN_I2C_SDA,
        .scl_io_num        = ATS_PIN_I2C_SCL,
        .clk_source        = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };

    esp_err_t err = i2c_new_master_bus(&cfg, &s_bus);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "bus init: %s", esp_err_to_name(err));
        s_bus = NULL;
    }

    return err;
}

static i2c_master_dev_handle_t dev_for(uint8_t addr)
{
    for (int i = 0; i < s_ndev; i++) {
        if (s_devs[i].addr == addr) {
            return s_devs[i].dev;
        }
    }

    if (s_bus == NULL || s_ndev >= I2C_MAX_DEV) {
        return NULL;
    }

    i2c_device_config_t dc = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address  = addr,
        .scl_speed_hz    = 100000,
    };

    i2c_master_dev_handle_t dev;
    if (i2c_master_bus_add_device(s_bus, &dc, &dev) != ESP_OK) {
        return NULL;
    }

    s_devs[s_ndev].addr = addr;
    s_devs[s_ndev].dev = dev;
    s_ndev++;
    return dev;
}

int i2c_bus_xfer(uint8_t addr, const void *wr, size_t wrlen,
                 void *rd, size_t rdlen)
{
    if (s_bus == NULL && i2c_bus_init() != ESP_OK) {
        return -1;
    }

    i2c_master_dev_handle_t dev = dev_for(addr);

    if (dev == NULL) {
        return -1;
    }

    esp_err_t err;

    if (wrlen > 0 && rdlen > 0) {
        err = i2c_master_transmit_receive(dev, (const uint8_t *)wr, wrlen,
                                          (uint8_t *)rd, rdlen, 100);
    } else if (wrlen > 0) {
        err = i2c_master_transmit(dev, (const uint8_t *)wr, wrlen, 100);
    } else if (rdlen > 0) {
        err = i2c_master_receive(dev, (uint8_t *)rd, rdlen, 100);
    } else {
        err = ESP_OK;
    }

    return err == ESP_OK ? 0 : -1;
}
