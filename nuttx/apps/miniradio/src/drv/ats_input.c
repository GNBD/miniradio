/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 */
#include <nuttx/config.h>

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>

#include <nuttx/sensors/qencoder.h>

#include "ats_input.h"
#include <arch/board/ats_mini_board.h>

static int      s_qe = -1;
static int32_t  s_qe_last;
static int32_t  s_remain;
static bool     s_btn;
static uint32_t s_btn_at;
static bool     s_long_sent;
static uint8_t  s_quad_last;

void ats_input_init(void)
{
  s_qe = open("/dev/qe0", O_RDONLY | O_CLOEXEC);

  if (s_qe >= 0)
    {
      int32_t pos = 0;

      if (ioctl(s_qe, QEIOC_POSITION, (unsigned long)&pos) == 0)
        {
          s_qe_last = pos;
        }
    }

  s_btn = false;
  s_long_sent = false;
  s_quad_last = ats_mini_enc_pins() & 3;
}

static int32_t read_qe_delta(void)
{
  int32_t pos = 0;

  if (s_qe < 0)
    {
      return 0;
    }

  if (ioctl(s_qe, QEIOC_POSITION, (unsigned long)&pos) < 0)
    {
      return 0;
    }

  int32_t d = pos - s_qe_last;

  s_qe_last = pos;
  return d;
}

/* 소프트웨어 쿼드러처: 상태 전이표로 ±1 */
static int32_t poll_quad(void)
{
  static const int8_t tbl[16] =
  {
     0, -1,  1,  0,
     1,  0,  0, -1,
    -1,  0,  0,  1,
     0,  1, -1,  0
  };

  uint8_t now = ats_mini_enc_pins() & 3;
  uint8_t idx = (uint8_t)((s_quad_last << 2) | now);

  s_quad_last = now;
  return tbl[idx & 0x0F];
}

void ats_input_poll(ats_input_ev_t *ev, uint32_t now_ms)
{
  int32_t raw = 0;

  memset(ev, 0, sizeof(*ev));

  if (s_qe >= 0)
    {
      raw = read_qe_delta();
    }
  else
    {
      raw = poll_quad();
    }

  /* 4엣지 = 디텐트 1 */

  if (raw != 0 && ((s_remain > 0 && raw < 0) || (s_remain < 0 && raw > 0)))
    {
      s_remain = 0;
    }

  s_remain += raw;

  int32_t detent = s_remain / 4;

  s_remain -= detent * 4;
  ev->delta = detent;

  bool down = (ats_mini_enc_pins() & 4) != 0;

  if (down && !s_btn)
    {
      s_btn = true;
      s_btn_at = now_ms;
      s_long_sent = false;
    }
  else if (down && s_btn)
    {
      if (!s_long_sent && (now_ms - s_btn_at) >= INPUT_LONG_MS)
        {
          s_long_sent = true;
          ev->longpress = true;
        }
    }
  else if (!down && s_btn)
    {
      s_btn = false;

      if (!s_long_sent && (now_ms - s_btn_at) >= 30 &&
          (now_ms - s_btn_at) < INPUT_LONG_MS)
        {
          ev->click = true;
        }
    }

  ev->down = down;
}
