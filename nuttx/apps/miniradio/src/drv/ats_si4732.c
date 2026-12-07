/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 *
 * SI4732-A10 드라이버 — NuttX /dev/i2c0 위에서 동작한다.
 * 모든 16비트 값은 빅엔디언(MSB 먼저)으로 보낸다(AN332).
 */
#include <nuttx/config.h>

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>
#include <stdio.h>
#include <sys/ioctl.h>

#include <nuttx/i2c/i2c_master.h>

#include <arch/board/ats_mini_pins.h>

#include <arch/board/ats_mini_board.h>
#include "ats_si4732.h"

/* ---- AN332 명령 ---- */

#define CMD_POWER_UP        0x01
#define CMD_GET_REV         0x10
#define CMD_POWER_DOWN      0x11
#define CMD_SET_PROPERTY    0x12
#define CMD_GET_PROPERTY    0x13
#define CMD_GET_INT_STATUS  0x14
#define CMD_FM_TUNE_FREQ    0x20
#define CMD_FM_SEEK_START   0x21
#define CMD_FM_TUNE_STATUS  0x22
#define CMD_FM_RSQ_STATUS   0x23
#define CMD_FM_RDS_STATUS   0x24
#define CMD_FM_AGC_OVERRIDE 0x28
#define CMD_AM_TUNE_FREQ    0x40
#define CMD_AM_SEEK_START   0x41
#define CMD_AM_TUNE_STATUS  0x42
#define CMD_AM_RSQ_STATUS   0x43
#define CMD_AM_AGC_OVERRIDE 0x48

#define ST_CTS              0x80
#define ST_ERR              0x40

#define POWERUP_XOSCEN      0x10
#define POWERUP_PATCH       0x20
#define POWERUP_FUNC_AM     0x01
#define POWERUP_FUNC_QUERY  0x0F
#define OPMODE_ANALOG       0x05

#define SEEK_UP             0x08

/* ---- 프로퍼티 ---- */

#define P_GPO_IEN           0x0001
#define P_SSB_BFO           0x0100
#define P_SSB_MODE          0x0101
#define P_FM_DEEMPH         0x1100
#define P_FM_CHFILT         0x1102
#define P_FM_BLEND_RSSI_ST  0x1800
#define P_FM_BLEND_RSSI_MO  0x1801
#define P_FM_BLEND_SNR_ST   0x1804
#define P_FM_BLEND_SNR_MO   0x1805
#define P_FM_BLEND_MP_ST    0x1808
#define P_FM_BLEND_MP_MO    0x1809
#define P_FM_RSQ_INT_SRC    0x1200
#define P_FM_SMUTE_MAX      0x1302
#define P_FM_SEEK_BOTTOM    0x1400
#define P_FM_SEEK_TOP       0x1401
#define P_FM_SEEK_SPACING   0x1402
#define P_FM_SEEK_SNR       0x1403
#define P_FM_SEEK_RSSI      0x1404
#define P_AM_CHFILT         0x3102
#define P_AM_AVC_MAXGAIN    0x3103
#define P_AM_SEEK_BOTTOM    0x3400
#define P_AM_SEEK_TOP       0x3401
#define P_AM_SEEK_SPACING   0x3402
#define P_AM_SEEK_SNR       0x3403
#define P_AM_SEEK_RSSI      0x3404
#define P_AM_SMUTE_MAX      0x3302
#define P_RX_VOLUME         0x4000
#define P_RX_HARD_MUTE      0x4001

#define CTS_TIMEOUT_US      200000
#define CHUNK               8

static int  g_fd = -1;
static bool g_rds_on;
static bool g_rsq_int;

/* -------------------------------------------------------------------------
 * I²C 바이트 이동
 * ----------------------------------------------------------------------- */

static int si_xfer(const uint8_t *w, int wlen, uint8_t *r, int rlen)
{
  struct i2c_msg_s msg[2];
  struct i2c_transfer_s xfer;
  int n = 0;

  if (g_fd < 0)
    {
      return -ENODEV;
    }

  if (wlen > 0)
    {
      msg[n].frequency = 100000;
      msg[n].addr      = ATS_SI_ADDR;
      msg[n].flags     = 0;
      msg[n].buffer    = (uint8_t *)w;
      msg[n].length    = (uint16_t)wlen;
      n++;
    }

  if (rlen > 0)
    {
      msg[n].frequency = 100000;
      msg[n].addr      = ATS_SI_ADDR;
      msg[n].flags     = I2C_M_READ;
      msg[n].buffer    = r;
      msg[n].length    = (uint16_t)rlen;
      n++;
    }

  xfer.msgv = msg;
  xfer.msgc = n;
  return ioctl(g_fd, I2CIOC_TRANSFER, (unsigned long)&xfer);
}

static int si_status(uint8_t *st)
{
  return si_xfer(NULL, 0, st, 1);
}

static int si_wait_cts(void)
{
  int waited = 0;
  uint8_t st;

  for (;;)
    {
      if (si_status(&st) < 0)
        {
          return -EIO;
        }

      if (st & ST_CTS)
        {
          return 0;
        }

      if (waited >= CTS_TIMEOUT_US)
        {
          return -ETIMEDOUT;
        }

      usleep(1000);
      waited += 1000;
    }
}

static int si_cmd(uint8_t op, const uint8_t *args, size_t nargs)
{
  uint8_t buf[8];
  int ret;

  if (nargs > sizeof(buf) - 1)
    {
      return -EINVAL;
    }

  ret = si_wait_cts();
  if (ret < 0)
    {
      return ret;
    }

  buf[0] = op;
  if (nargs)
    {
      memcpy(&buf[1], args, nargs);
    }

  ret = si_xfer(buf, (int)nargs + 1, NULL, 0);
  if (ret < 0)
    {
      return ret;
    }

  return si_wait_cts();
}

static int si_cmd_read(uint8_t op, const uint8_t *args, size_t nargs,
                       uint8_t *resp, size_t nresp)
{
  uint8_t buf[8];
  uint8_t frame[24];
  int ret;

  if (nargs > sizeof(buf) - 1 || nresp + 1 > sizeof(frame))
    {
      return -EINVAL;
    }

  ret = si_wait_cts();
  if (ret < 0)
    {
      return ret;
    }

  buf[0] = op;
  if (nargs)
    {
      memcpy(&buf[1], args, nargs);
    }

  ret = si_xfer(buf, (int)nargs + 1, frame, (int)nresp + 1);
  if (ret < 0)
    {
      return ret;
    }

  if (frame[0] & ST_ERR)
    {
      return -EIO;
    }

  memcpy(resp, &frame[1], nresp);
  return 0;
}

/* -------------------------------------------------------------------------
 * 수명
 * ----------------------------------------------------------------------- */

int ats_si_open(void)
{
  g_fd = open("/dev/i2c0", O_RDONLY | O_CLOEXEC);
  if (g_fd < 0)
    {
      return -errno;
    }

  return 0;
}

void ats_si_close(void)
{
  if (g_fd >= 0)
    {
      close(g_fd);
      g_fd = -1;
    }
}

int ats_si_power_down(void)
{
  return si_cmd(CMD_POWER_DOWN, NULL, 0);
}

int ats_si_power_up(int func, bool patch)
{
  uint8_t args[2];

  args[0] = (uint8_t)(POWERUP_XOSCEN | (patch ? POWERUP_PATCH : 0) |
                      (func ? POWERUP_FUNC_AM : 0));
  args[1] = OPMODE_ANALOG;
  return si_cmd(CMD_POWER_UP, args, 2);
}

int ats_si_rev(ats_si_rev_t *out)
{
  uint8_t raw[6];
  int ret = si_cmd_read(CMD_GET_REV, NULL, 0, raw, sizeof(raw));

  if (ret < 0)
    {
      return ret;
    }

  out->pn       = raw[0];
  out->fw_major = raw[1];
  out->fw_minor = raw[2];
  out->chip_rev = raw[5];
  return 0;
}

/* -------------------------------------------------------------------------
 * 프로퍼티
 * ----------------------------------------------------------------------- */

int ats_si_set_prop(uint16_t prop, uint16_t value)
{
  uint8_t frame[6];

  frame[0] = 0x00;                          /* NUM_PROPS = 0 -> 1개 */
  frame[1] = (uint8_t)(prop >> 8);
  frame[2] = (uint8_t)(prop & 0xFF);
  frame[3] = (uint8_t)(value >> 8);
  frame[4] = (uint8_t)(value & 0xFF);

  return si_cmd(CMD_SET_PROPERTY, frame, 5);
}

int ats_si_get_prop(uint16_t prop, uint16_t *value)
{
  uint8_t args[2];
  uint8_t raw[2];
  int ret;

  args[0] = (uint8_t)(prop >> 8);
  args[1] = (uint8_t)(prop & 0xFF);

  ret = si_cmd_read(CMD_GET_PROPERTY, args, 2, raw, 2);
  if (ret < 0)
    {
      return ret;
    }

  *value = (uint16_t)((raw[0] << 8) | raw[1]);
  return 0;
}

/* -------------------------------------------------------------------------
 * 튜닝
 * ----------------------------------------------------------------------- */

int ats_si_fm_tune(uint32_t hz)
{
  uint32_t units = (hz + 5000) / 10000;
  uint8_t args[4];

  if (units < 6400 || units > 10800)
    {
      return -EINVAL;
    }

  args[0] = 0x00;
  args[1] = (uint8_t)(units >> 8);
  args[2] = (uint8_t)(units & 0xFF);
  args[3] = 0x00;                    /* ANTCAP 자동 */

  int ret = si_cmd(CMD_FM_TUNE_FREQ, args, sizeof(args));
  if (ret < 0)
    {
      return ret;
    }

  usleep(35000);                     /* 튜닝 안정화 */
  return 0;
}

int ats_si_am_tune(uint32_t hz, uint8_t sideband)
{
  uint32_t units = (hz + 500) / 1000;
  uint8_t args[5];

  if (units < 149 || units > 30000 || sideband > ATS_SB_USB)
    {
      return -EINVAL;
    }

  args[0] = (uint8_t)(sideband << 6);            /* bit7:6 LSB/USB */
  args[1] = (uint8_t)(units >> 8);
  args[2] = (uint8_t)(units & 0xFF);
  args[3] = 0x00;
  args[4] = (uint8_t)(units > 1800 ? 1 : 0);     /* SW는 ANTCAPL=1 */

  int ret = si_cmd(CMD_AM_TUNE_FREQ, args, sizeof(args));
  if (ret < 0)
    {
      return ret;
    }

  usleep(35000);
  return 0;
}

int ats_si_tune_status(bool fm, uint32_t *freq_hz, bool *stc)
{
  uint8_t arg = 0x01;                /* INTACK */
  uint8_t raw[7];
  int ret = si_cmd_read(fm ? CMD_FM_TUNE_STATUS : CMD_AM_TUNE_STATUS,
                        &arg, 1, raw, sizeof(raw));

  if (ret < 0)
    {
      return ret;
    }

  if (freq_hz)
    {
      uint32_t units = ((uint32_t)raw[2] << 8) | raw[3];

      *freq_hz = fm ? units * 10000u : units * 1000u;
    }

  if (stc)
    {
      *stc = (raw[0] & 0x01) != 0;
    }

  return 0;
}

/* -------------------------------------------------------------------------
 * 신호 품질
 * ----------------------------------------------------------------------- */

static void rsq_parse(const uint8_t *raw, bool fm, ats_si_rsq_t *out)
{
  memset(out, 0, sizeof(*out));
  out->valid     = (raw[1] & 0x01) != 0;
  out->afc_rail  = (raw[1] & 0x02) != 0;
  out->soft_mute = (raw[1] & 0x08) != 0;
  out->stereo    = (raw[2] & 0x80) != 0;
  out->rssi      = raw[3];
  out->snr       = raw[4];
  out->multipath = fm ? raw[5] : 0;
  out->offset    = (int8_t)raw[6];
}

int ats_si_fm_rsq(ats_si_rsq_t *out)
{
  uint8_t arg = 0x01;
  uint8_t raw[7];
  int ret;

  if (!g_rsq_int)
    {
      ats_si_set_prop(P_FM_RSQ_INT_SRC, 0x000F);
      g_rsq_int = true;
    }

  ret = si_cmd_read(CMD_FM_RSQ_STATUS, &arg, 1, raw, sizeof(raw));
  if (ret < 0)
    {
      return ret;
    }

  rsq_parse(raw, true, out);
  return 0;
}

int ats_si_am_rsq(ats_si_rsq_t *out)
{
  uint8_t arg = 0x01;
  uint8_t raw[7];
  int ret = si_cmd_read(CMD_AM_RSQ_STATUS, &arg, 1, raw, sizeof(raw));

  if (ret < 0)
    {
      return ret;
    }

  rsq_parse(raw, false, out);
  return 0;
}

/* -------------------------------------------------------------------------
 * 오디오/필터
 * ----------------------------------------------------------------------- */

int ats_si_volume(uint8_t vol)
{
  if (vol > 63)
    {
      vol = 63;
    }

  return ats_si_set_prop(P_RX_VOLUME, vol);
}

int ats_si_hard_mute(bool mute)
{
  return ats_si_set_prop(P_RX_HARD_MUTE, mute ? 0x0003 : 0x0000);
}

int ats_si_fm_bw(uint8_t code)
{
  if (code > 4)
    {
      code = 0;
    }

  return ats_si_set_prop(P_FM_CHFILT, code);
}

int ats_si_am_bw(uint8_t code, bool line_filter)
{
  uint16_t val = (uint16_t)(code & 0x0F);

  if (code > 6)
    {
      val = 3;
    }

  if (line_filter)
    {
      val |= 0x0100;
    }

  return ats_si_set_prop(P_AM_CHFILT, val);
}

int ats_si_ssb_bw(uint8_t code)
{
  /* AN332 0x0101: AUDIOBW[3:0], SBCUTFLT[7:4], AVCEN[12], SMUTESEL[13],
   * DSP_AFCDIS[15].  좁은 대역(1.2k 이하)은 밴드패스, 넓은 대역은 로우패스.
   */

  uint8_t sbcut = (code <= 0 || code == 4 || code == 5) ? 0 : 1;
  uint16_t v = (uint16_t)((code & 0x0F) | ((uint16_t)sbcut << 4) |
                          (1u << 12) | (1u << 15));

  return ats_si_set_prop(P_SSB_MODE, v);
}

int ats_si_bfo(int16_t hz)
{
  if (hz < -16383)
    {
      hz = -16383;
    }
  else if (hz > 16383)
    {
      hz = 16383;
    }

  return ats_si_set_prop(P_SSB_BFO, (uint16_t)hz);
}

int ats_si_deemph(bool us75)
{
  return ats_si_set_prop(P_FM_DEEMPH, us75 ? 1 : 0);
}

int ats_si_softmute(uint8_t atten_db, bool am)
{
  if (atten_db > 63)
    {
      atten_db = 63;
    }

  return ats_si_set_prop(am ? P_AM_SMUTE_MAX : P_FM_SMUTE_MAX, atten_db);
}

int ats_si_am_avc(uint8_t gain_db)
{
  uint16_t v;

  if (gain_db < 12)
    {
      gain_db = 12;
    }
  else if (gain_db > 90)
    {
      gain_db = 90;
    }

  v = (uint16_t)((uint32_t)gain_db * 340u);
  if (v < 0x1000)
    {
      v = 0x1000;
    }
  else if (v > 0x7800)
    {
      v = 0x7800;
    }

  return ats_si_set_prop(P_AM_AVC_MAXGAIN, v);
}

int ats_si_agc(int8_t index)
{
  /* FM_AGC_OVERRIDE(0x28): ARG1 bit0 RFAGCDIS, ARG2 LNA_GAIN_INDEX */
  uint8_t args[2];

  args[0] = (uint8_t)(index < 0 ? 0x00 : 0x01);
  args[1] = (uint8_t)(index < 0 ? 0x00 : (uint8_t)index);
  return si_cmd(CMD_FM_AGC_OVERRIDE, args, sizeof(args));
}

int ats_si_agc_am(int8_t index)
{
  uint8_t args[2];

  args[0] = (uint8_t)(index < 0 ? 0x00 : 0x01);
  args[1] = (uint8_t)(index < 0 ? 0x00 : (uint8_t)index);
  return si_cmd(CMD_AM_AGC_OVERRIDE, args, sizeof(args));
}

int ats_si_mono(bool force_mono)
{
  int ret = 0;

  if (force_mono)
    {
      ats_si_set_prop(P_FM_BLEND_RSSI_ST, 127);
      ats_si_set_prop(P_FM_BLEND_RSSI_MO, 127);
      ats_si_set_prop(P_FM_BLEND_SNR_ST, 127);
      ats_si_set_prop(P_FM_BLEND_SNR_MO, 127);
      ats_si_set_prop(P_FM_BLEND_MP_ST, 0);
      ret = ats_si_set_prop(P_FM_BLEND_MP_MO, 0);
    }
  else
    {
      ats_si_set_prop(P_FM_BLEND_RSSI_ST, 49);
      ats_si_set_prop(P_FM_BLEND_RSSI_MO, 30);
      ats_si_set_prop(P_FM_BLEND_SNR_ST, 27);
      ats_si_set_prop(P_FM_BLEND_SNR_MO, 14);
      ats_si_set_prop(P_FM_BLEND_MP_ST, 20);
      ret = ats_si_set_prop(P_FM_BLEND_MP_MO, 60);
    }

  return ret;
}

int ats_si_rds_enable(bool on)
{
  int ret = ats_si_set_prop(0x1500, on ? 0x0001 : 0x0000);

  if (ret == 0)
    {
      ret = ats_si_set_prop(0x1502, on ? 0xAAA1 : 0x0000);
    }

  g_rds_on = on;
  return ret;
}

int ats_si_rds_status(ats_si_rds_t *out)
{
  uint8_t arg = 0x00;
  uint8_t raw[12];
  int ret;

  if (!g_rds_on)
    {
      return -ENODATA;
    }

  arg = 0x00;
  ret = si_cmd_read(CMD_FM_RDS_STATUS, &arg, 1, raw, sizeof(raw));
  if (ret < 0)
    {
      return ret;
    }

  out->synced = (raw[1] & 0x01) != 0;
  out->block[0] = (uint16_t)((raw[3] << 8) | raw[4]);
  out->block[1] = (uint16_t)((raw[5] << 8) | raw[6]);
  out->block[2] = (uint16_t)((raw[7] << 8) | raw[8]);
  out->block[3] = (uint16_t)((raw[9] << 8) | raw[10]);
  out->errors = raw[11];
  return 0;
}

/* -------------------------------------------------------------------------
 * 탐색 / 스캔
 * ----------------------------------------------------------------------- */

int ats_si_seek(bool up, bool fm, uint32_t bottom_hz, uint32_t top_hz,
                uint32_t spacing_hz, uint8_t rssi_thr, uint8_t snr_thr)
{
  uint32_t div = fm ? 10000u : 1000u;
  uint32_t bottom = (bottom_hz + div / 2) / div;
  uint32_t top = (top_hz + div / 2) / div;
  uint32_t spacing = (spacing_hz + div / 2) / div;
  uint8_t thrmax = fm ? 127 : 63;

  if (spacing < 1)
    {
      spacing = 1;
    }

  if (rssi_thr > thrmax) rssi_thr = thrmax;
  if (snr_thr > thrmax)  snr_thr = thrmax;

  if (fm)
    {
      if (bottom < 6400 || top > 10800 || bottom >= top)
        {
          return -EINVAL;
        }

      ats_si_set_prop(P_FM_SEEK_BOTTOM, (uint16_t)bottom);
      ats_si_set_prop(P_FM_SEEK_TOP, (uint16_t)top);
      ats_si_set_prop(P_FM_SEEK_SPACING, (uint16_t)spacing);
      ats_si_set_prop(P_FM_SEEK_RSSI, rssi_thr);
      ats_si_set_prop(P_FM_SEEK_SNR, snr_thr);

      uint8_t arg = (uint8_t)(up ? SEEK_UP : 0x00);
      return si_cmd(CMD_FM_SEEK_START, &arg, 1);
    }

  if (bottom < 149 || top > 30000 || bottom >= top)
    {
      return -EINVAL;
    }

  ats_si_set_prop(P_AM_SEEK_BOTTOM, (uint16_t)bottom);
  ats_si_set_prop(P_AM_SEEK_TOP, (uint16_t)top);
  ats_si_set_prop(P_AM_SEEK_SPACING, (uint16_t)spacing);
  ats_si_set_prop(P_AM_SEEK_RSSI, rssi_thr);
  ats_si_set_prop(P_AM_SEEK_SNR, snr_thr);

  {
    uint8_t args[5];

    args[0] = (uint8_t)(up ? SEEK_UP : 0x00);
    args[1] = 0x00;
    args[2] = 0x00;
    args[3] = 0x00;
    args[4] = (uint8_t)(bottom > 1800 ? 1 : 0);
    return si_cmd(CMD_AM_SEEK_START, args, sizeof(args));
  }
}

int ats_si_int_status(uint8_t *raw)
{
  uint8_t tmp[1];

  int ret = si_cmd_read(CMD_GET_INT_STATUS, NULL, 0, tmp, 1);
  if (ret < 0)
    {
      return ret;
    }

  *raw = tmp[0];
  return 0;
}

/* -------------------------------------------------------------------------
 * SSB 패치
 * ----------------------------------------------------------------------- */

int ats_si_ssb_prepare(uint8_t ssb_bw)
{
  const uint8_t *p;
  size_t off;
  int ret;

  ret = ats_si_power_down();
  if (ret < 0)
    {
      return ret;
    }

  usleep(10000);

  /* FUNC=15로 라이브러리 ID 조회 (패치 전 관례) */
  {
    uint8_t args[2] = { (uint8_t)(POWERUP_XOSCEN | POWERUP_FUNC_QUERY),
                        OPMODE_ANALOG };
    uint8_t raw[7];

    if (si_cmd_read(CMD_POWER_UP, args, 2, raw, sizeof(raw)) == 0)
      {
        usleep(2000);
      }
  }

  ret = ats_si_power_up(1, true);
  if (ret < 0)
    {
      return ret;
    }

  usleep(50000);

  for (off = 0; off < ats_ssb_patch_size; off += CHUNK)
    {
      size_t n = ats_ssb_patch_size - off;
      uint8_t buf[CHUNK];
      uint8_t st;

      if (n > CHUNK)
        {
          n = CHUNK;
        }

      memcpy(buf, ats_ssb_patch + off, n);
      if (n < CHUNK)
        {
          memset(buf + n, 0, CHUNK - n);
        }

      p = buf;
      ret = si_xfer(p, CHUNK, NULL, 0);
      if (ret < 0)
        {
          return ret;
        }

      /* 청크마다 CTS 확인 */
      {
        int waited = 0;

        for (;;)
          {
            if (si_status(&st) < 0)
              {
                return -EIO;
              }

            if (st & ST_CTS)
              {
                break;
              }

            if (waited >= CTS_TIMEOUT_US)
              {
                return -ETIMEDOUT;
              }

            usleep(500);
            waited += 500;
          }
      }
    }

  return ats_si_ssb_bw(ssb_bw);
}
