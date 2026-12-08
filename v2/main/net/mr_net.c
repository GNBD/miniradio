/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 */
#include <string.h>
#include <stdlib.h>

#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_log.h"

#include "mr_net.h"
#include "mr_wifi.h"

static const char *TAG = "http";

typedef struct
{
  char  *buf;
  size_t max;
  size_t len;
  bool   overflow;
} sink_t;

static esp_err_t on_data(esp_http_client_event_t *ev)
{
  sink_t *s = (sink_t *)ev->user_data;

  if (ev->event_id == HTTP_EVENT_ON_DATA && s != NULL)
    {
      if (s->len + (size_t)ev->data_len > s->max - 1)
        {
          s->overflow = true;
          return ESP_OK;        /* 더 받지 않고 정상 종료로 넘긴다 */
        }

      memcpy(s->buf + s->len, ev->data, (size_t)ev->data_len);
      s->len += (size_t)ev->data_len;
      s->buf[s->len] = 0;
    }

  return ESP_OK;
}

int mr_http_get(const char *url, char *body, size_t max,
                int *status_out, int timeout_ms)
{
  sink_t sink;
  esp_http_client_config_t cfg;

  if (url == NULL || body == NULL || max < 2)
    {
      return -1;
    }

  if (strncmp(url, "http://", 7) != 0 && strncmp(url, "https://", 8) != 0)
    {
      return -1;
    }

  if (!mr_wifi_connected())
    {
      ESP_LOGW(TAG, "not connected");
      return -1;
    }

  if (timeout_ms <= 0)
    {
      timeout_ms = MR_HTTP_DEFAULT_TIMEOUT_MS;
    }

  memset(&sink, 0, sizeof(sink));
  sink.buf = body;
  sink.max = max;
  body[0] = 0;

  memset(&cfg, 0, sizeof(cfg));
  cfg.url                = url;
  cfg.timeout_ms         = timeout_ms;
  cfg.buffer_size        = 2048;
  cfg.buffer_size_tx     = 1024;
  cfg.disable_auto_redirect = false;
  cfg.max_redirection_count = 3;
  cfg.crt_bundle_attach  = esp_crt_bundle_attach;
  cfg.event_handler      = on_data;
  cfg.user_data          = &sink;

  esp_http_client_handle_t cli = esp_http_client_init(&cfg);

  if (cli == NULL)
    {
      return -1;
    }

  esp_err_t err = esp_http_client_perform(cli);
  int status = esp_http_client_get_status_code(cli);

  esp_http_client_cleanup(cli);

  if (err != ESP_OK)
    {
      ESP_LOGW(TAG, "GET %s: %s", url, esp_err_to_name(err));
      body[0] = 0;
      return -1;
    }

  if (status_out != NULL)
    {
      *status_out = status;
    }

  return 0;
}
