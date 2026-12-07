/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 */
#include <nuttx/config.h>

#include <string.h>
#include <stdio.h>

#include "mr_store.h"
#include "mr_radio.h"
#include <arch/board/ats_mini_board.h>

#define STORE_MAGIC   0x4D524E58u     /* "MRNX" */
#define STORE_VERSION 1

typedef struct
{
  uint32_t      magic;
  uint16_t      version;
  uint16_t      size;
  uint32_t      crc;
  mr_settings_t cfg;
} store_blob_t;

static bool     s_dirty;
static uint32_t s_dirty_at;

static uint32_t crc32(const void *data, size_t len)
{
  const uint8_t *p = (const uint8_t *)data;
  uint32_t crc = 0xFFFFFFFFu;
  size_t i;
  int b;

  for (i = 0; i < len; i++)
    {
      crc ^= p[i];

      for (b = 0; b < 8; b++)
        {
          crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)(-(int32_t)(crc & 1)));
        }
    }

  return ~crc;
}

bool mr_store_load(void)
{
  store_blob_t blob;

  memset(&blob, 0, sizeof(blob));

  if (ats_mini_nv_read(&blob, sizeof(blob)) < 0)
    {
      return false;
    }

  if (blob.magic != STORE_MAGIC || blob.version != STORE_VERSION ||
      blob.size != sizeof(mr_settings_t))
    {
      return false;
    }

  if (blob.crc != crc32(&blob.cfg, sizeof(blob.cfg)))
    {
      return false;
    }

  /* 저장된 값 중 범위를 벗어난 것은 기본값으로 되돌린다 */

  if (blob.cfg.band < 0 || blob.cfg.band >= MR_BAND_COUNT)
    {
      return false;
    }

  if (blob.cfg.mode < 0 || blob.cfg.mode > MR_MODE_USB)
    {
      return false;
    }

  if (blob.cfg.volume > 63)
    {
      blob.cfg.volume = 40;
    }

  if (blob.cfg.brightness < 10 || blob.cfg.brightness > 100)
    {
      blob.cfg.brightness = 100;
    }

  mr_cfg = blob.cfg;
  return true;
}

bool mr_store_save(void)
{
  store_blob_t blob;

  memset(&blob, 0, sizeof(blob));
  blob.magic = STORE_MAGIC;
  blob.version = STORE_VERSION;
  blob.size = (uint16_t)sizeof(mr_settings_t);
  blob.cfg = mr_cfg;
  blob.crc = crc32(&blob.cfg, sizeof(blob.cfg));

  s_dirty = false;

  return ats_mini_nv_write(&blob, sizeof(blob)) == 0;
}

void mr_store_mark_dirty(void)
{
  /* 디바운스 시각은 첫 변경 때 정해 두고, 연속 입력으로 미루지 않는다 */
  s_dirty = true;
}

bool mr_store_flush_due(uint32_t now_ms)
{
  if (!s_dirty)
    {
      return false;
    }

  if (s_dirty_at == 0)
    {
      s_dirty_at = now_ms;
      return false;
    }

  if (now_ms == 0)
    {
      return false;
    }

  if ((int32_t)(now_ms - s_dirty_at) >= 2000)
    {
      s_dirty_at = 0;
      return mr_store_save();
    }

  return false;
}
