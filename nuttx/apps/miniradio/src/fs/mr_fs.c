/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 *
 * /flash (SMARTFS) 마운트와 파일 조작. NuttX에서는 SMARTFS, PC 시뮬레이터에서는
 * 작업 디렉터리의 flash/ 를 같은 경로로 쓴다.
 */
#include <nuttx/config.h>

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef MR_SIM
#  include <sys/ioctl.h>
#  include <sys/mount.h>
#  include <nuttx/fs/ioctl.h>
#  include <nuttx/fs/smart.h>
#  include <arch/board/ats_mini_board.h>
#endif

#include "mr_fs.h"

static bool s_ready;

/* ---- 경로 ---- */

const char *mr_fs_root(void)
{
  return MR_FS_BASE;
}

bool mr_fs_ready(void)
{
  return s_ready;
}

const char *mr_fs_resolve(const char *path, char *out, size_t len)
{
  const char *p = path;

  if (p == NULL || *p == 0)
    {
      return NULL;
    }

  if (*p == '/')
    {
      snprintf(out, len, "%s", p);
    }
  else if (strncmp(p, MR_FS_BASE, strlen(MR_FS_BASE)) == 0 &&
           (p[strlen(MR_FS_BASE)] == '/' || p[strlen(MR_FS_BASE)] == 0))
    {
      /* 이미 파일시스템 기준 경로(시뮬레이터의 "flash/...") */
      snprintf(out, len, "%s", p);
    }
  else
    {
      snprintf(out, len, "%s/%s", MR_FS_BASE, p);
    }

  /* /flash 밖으로 나가는 경로는 거부한다 */

  if (strncmp(out, MR_FS_BASE, strlen(MR_FS_BASE)) != 0)
    {
      return NULL;
    }

  if (strstr(out, "..") != NULL)
    {
      return NULL;
    }

  return out;
}

/* ---- CRC32 (신뢰 목록용) ---- */

uint32_t mr_fs_crc(const char *path)
{
  char full[MR_FS_PATH_MAX];
  uint8_t buf[256];
  uint32_t crc = 0xFFFFFFFFu;
  ssize_t n;
  int fd;
  int b;

  if (mr_fs_resolve(path, full, sizeof(full)) == NULL)
    {
      return 0;
    }

  fd = open(full, O_RDONLY);
  if (fd < 0)
    {
      return 0;
    }

  while ((n = read(fd, buf, sizeof(buf))) > 0)
    {
      ssize_t i;

      for (i = 0; i < n; i++)
        {
          crc ^= buf[i];

          for (b = 0; b < 8; b++)
            {
              crc = (crc >> 1) ^
                    (0xEDB88320u & (uint32_t)(-(int32_t)(crc & 1)));
            }
        }
    }

  close(fd);
  return (n < 0) ? 0 : ~crc;
}

/* ---- 기본 파일 연산 ---- */

long mr_fs_size(const char *path)
{
  char full[MR_FS_PATH_MAX];
  struct stat st;

  if (mr_fs_resolve(path, full, sizeof(full)) == NULL)
    {
      return -1;
    }

  if (stat(full, &st) != 0)
    {
      return -1;
    }

  return (long)st.st_size;
}

bool mr_fs_exists(const char *path)
{
  char full[MR_FS_PATH_MAX];
  struct stat st;

  if (mr_fs_resolve(path, full, sizeof(full)) == NULL)
    {
      return false;
    }

  return stat(full, &st) == 0;
}

bool mr_fs_is_dir(const char *path)
{
  char full[MR_FS_PATH_MAX];
  struct stat st;

  if (mr_fs_resolve(path, full, sizeof(full)) == NULL)
    {
      return false;
    }

  return stat(full, &st) == 0 && S_ISDIR(st.st_mode);
}

int mr_fs_read(const char *path, char *buf, size_t max)
{
  char full[MR_FS_PATH_MAX];
  int fd;
  ssize_t n;

  if (max == 0 || mr_fs_resolve(path, full, sizeof(full)) == NULL)
    {
      return -EINVAL;
    }

  fd = open(full, O_RDONLY);
  if (fd < 0)
    {
      return -ENOENT;
    }

  n = read(fd, buf, max - 1);
  close(fd);

  if (n < 0)
    {
      return -EIO;
    }

  buf[n] = 0;
  return (int)n;
}

int mr_fs_write(const char *path, const void *data, size_t len)
{
  char full[MR_FS_PATH_MAX];
  int fd;
  ssize_t n;

  if (mr_fs_resolve(path, full, sizeof(full)) == NULL)
    {
      return -EINVAL;
    }

  fd = open(full, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd < 0)
    {
      return -EIO;
    }

  n = write(fd, data, len);
  close(fd);
  return (n == (ssize_t)len) ? 0 : -EIO;
}

int mr_fs_append(const char *path, const void *data, size_t len)
{
  char full[MR_FS_PATH_MAX];
  int fd;
  ssize_t n;

  if (mr_fs_resolve(path, full, sizeof(full)) == NULL)
    {
      return -EINVAL;
    }

  fd = open(full, O_WRONLY | O_CREAT | O_APPEND, 0644);
  if (fd < 0)
    {
      return -EIO;
    }

  n = write(fd, data, len);
  close(fd);
  return (n == (ssize_t)len) ? 0 : -EIO;
}

int mr_fs_remove(const char *path)
{
  char full[MR_FS_PATH_MAX];

  if (mr_fs_resolve(path, full, sizeof(full)) == NULL)
    {
      return -EINVAL;
    }

  return (unlink(full) == 0) ? 0 : -EIO;
}

int mr_fs_mkdir(const char *path)
{
  char full[MR_FS_PATH_MAX];

  if (mr_fs_resolve(path, full, sizeof(full)) == NULL)
    {
      return -EINVAL;
    }

  if (mkdir(full, 0755) == 0 || errno == EEXIST)
    {
      return 0;
    }

  return -EIO;
}

int mr_fs_list(const char *path, mr_fs_list_cb cb, void *arg, int max)
{
  char full[MR_FS_PATH_MAX];
  DIR *dir;
  struct dirent *de;
  int n = 0;

  if (mr_fs_resolve(path, full, sizeof(full)) == NULL)
    {
      return -EINVAL;
    }

  dir = opendir(full);
  if (dir == NULL)
    {
      return -ENOENT;
    }

  while ((de = readdir(dir)) != NULL && n < max)
    {
      char child[MR_FS_PATH_MAX + 64];
      struct stat st;
      bool isdir;

      if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
        {
          continue;
        }

      /* .trust / .enabled 같은 내부 파일은 목록에 보이지 않는다 */

      if (de->d_name[0] == '.')
        {
          continue;
        }

      snprintf(child, sizeof(child), "%s/%s", full, de->d_name);

      if (stat(child, &st) != 0)
        {
          continue;
        }

      isdir = S_ISDIR(st.st_mode);
      cb(arg, de->d_name, isdir ? 0 : (uint32_t)st.st_size, isdir);
      n++;
    }

  closedir(dir);
  return n;
}

/* ---- 신뢰 목록 (.trust) ---- */

#define TRUST_FILE MR_FS_ADDONS "/.trust"

bool mr_fs_is_trusted(const char *name)
{
  char buf[512];
  uint32_t crc;
  int n;
  char *p;
  const char *base = strrchr(name, '/');

  base = (base != NULL) ? base + 1 : name;

  crc = mr_fs_crc(name);

  if (crc == 0)
    {
      return false;
    }

  n = mr_fs_read(TRUST_FILE, buf, sizeof(buf));
  if (n <= 0)
    {
      return false;
    }

  for (p = buf; *p != 0; )
    {
      char line[64];
      char nm[48];
      unsigned long want = 0;
      char *nl = strchr(p, '\n');
      size_t len = (nl != NULL) ? (size_t)(nl - p) : strlen(p);

      if (len >= sizeof(line))
        {
          len = sizeof(line) - 1;
        }

      memcpy(line, p, len);
      line[len] = 0;

      if (sscanf(line, "%lx %47s", &want, nm) == 2)
        {
          if (strcmp(nm, base) == 0 && (uint32_t)want == crc)
            {
              return true;
            }
        }

      if (nl == NULL)
        {
          break;
        }

      p = nl + 1;
    }

  return false;
}

/* ---- 서비스 켜짐 상태 (.enabled) ---- */

#define ENABLED_FILE MR_FS_ADDONS "/.enabled"

bool mr_fs_service_enabled(const char *name)
{
  char buf[512];
  int n;
  char *p;

  n = mr_fs_read(ENABLED_FILE, buf, sizeof(buf));
  if (n <= 0)
    {
      return false;
    }

  for (p = buf; *p != 0; )
    {
      char *nl = strchr(p, '\n');
      size_t len = (nl != NULL) ? (size_t)(nl - p) : strlen(p);

      if (len == strlen(name) && strncmp(p, name, len) == 0)
        {
          return true;
        }

      if (nl == NULL)
        {
          break;
        }

      p = nl + 1;
    }

  return false;
}

void mr_fs_set_service_enabled(const char *name, bool on)
{
  char buf[512];
  char out[512];
  size_t o = 0;
  int n;
  char *p;
  bool found = false;

  n = mr_fs_read(ENABLED_FILE, buf, sizeof(buf));
  if (n < 0)
    {
      buf[0] = 0;
    }

  for (p = buf; *p != 0; )
    {
      char *nl = strchr(p, '\n');
      size_t len = (nl != NULL) ? (size_t)(nl - p) : strlen(p);

      if (len == strlen(name) && strncmp(p, name, len) == 0)
        {
          found = true;

          if (on && o + len + 2 < sizeof(out))
            {
              memcpy(out + o, name, len);
              o += len;
              out[o++] = '\n';
            }
        }
      else if (len > 0 && o + len + 2 < sizeof(out))
        {
          memcpy(out + o, p, len);
          o += len;
          out[o++] = '\n';
        }

      if (nl == NULL)
        {
          break;
        }

      p = nl + 1;
    }

  if (on && !found && o + strlen(name) + 2 < sizeof(out))
    {
      memcpy(out + o, name, strlen(name));
      o += strlen(name);
      out[o++] = '\n';
    }

  out[o] = 0;
  mr_fs_write(ENABLED_FILE, out, o);
}

/* ---- 첫 부팅: 샘플 애드온 ---- */

#define SAMPLE_SIGNAL                                                   \
  "-- @type app\n"                                                      \
  "-- @name Signal meter\n"                                             \
  "\n"                                                                  \
  "local function bar(x, y, w, h, pct, color)\n"                        \
  "  mr.rect(x, y, w, h, mr.COLOR_TRACK, h // 2)\n"                     \
  "  if pct > 0 then\n"                                                 \
  "    mr.rect(x, y, (w * pct) // 100, h, color, h // 2)\n"             \
  "  end\n"                                                             \
  "end\n"                                                               \
  "\n"                                                                  \
  "local function draw()\n"                                             \
  "  local rssi, snr = mr.get_rssi(), mr.get_snr()\n"                   \
  "  local hz = mr.get_freq()\n"                                        \
  "  mr.clear(mr.COLOR_BG)\n"                                           \
  "  mr.text(10, 8, \"Signal meter\", mr.COLOR_TEXT, 15)\n"             \
  "  mr.text(10, 32, mr.get_band_name(), mr.COLOR_TEXT2, 10)\n"         \
  "  mr.text(200, 8, string.format(\"%.3f MHz\", hz / 1000000),\n"      \
  "          mr.COLOR_TEXT2, 10)\n"                                     \
  "  mr.text(10, 54, \"RSSI\", mr.COLOR_TEXT2, 10)\n"                   \
  "  bar(48, 52, 210, 10, (rssi * 100) // 60, mr.COLOR_ACCENT)\n"       \
  "  mr.text(266, 50, rssi .. \" dBuV\", mr.COLOR_TEXT, 12)\n"          \
  "  mr.text(10, 74, \"SNR\", mr.COLOR_TEXT2, 10)\n"                    \
  "  bar(48, 72, 210, 10, (snr * 100) // 30, mr.COLOR_GREEN)\n"         \
  "  mr.text(266, 70, snr .. \" dB\", mr.COLOR_TEXT, 12)\n"             \
  "  mr.text(10, 100, \"turn: tune   click: band   hold: exit\",\n"     \
  "          mr.COLOR_TEXT3, 10)\n"                                     \
  "end\n"                                                               \
  "\n"                                                                  \
  "while true do\n"                                                     \
  "  draw()\n"                                                          \
  "  mr.flush()\n"                                                      \
  "  local ev, d = mr.poll_input()\n"                                   \
  "  if ev == \"long\" then mr.exit() end\n"                            \
  "  if ev == \"left\" or ev == \"right\" then mr.set_freq(mr.get_freq()\n" \
  "      + (ev == \"right\" and mr.get_step() or -mr.get_step())) end\n" \
  "  if ev == \"click\" then mr.set_band((mr.get_band() + 1) % 14) end\n" \
  "  mr.sleep(150)\n"                                                   \
  "end\n"

#define SAMPLE_MORSE                                                    \
  "-- @type app\n"                                                      \
  "-- @name Morse trainer\n"                                            \
  "\n"                                                                  \
  "local code = {\n"                                                    \
  "  A = \".-\",   B = \"-...\", C = \"-.-.\", D = \"-..\", E = \".\",\n" \
  "  F = \"..-.\", G = \"--.\",  H = \"....\", I = \"..\",  J = \".---\",\n" \
  "  K = \"-.-\",  L = \".-..\", M = \"--\",   N = \"-.\",  O = \"---\",\n" \
  "  P = \".--.\", Q = \"--.-\", R = \".-.\",  S = \"...\", T = \"-\",\n" \
  "  U = \"..-\",  V = \"...-\", W = \".--\",  X = \"-..-\", Y = \"-.--\",\n" \
  "  Z = \"--..\",\n"                                                   \
  "}\n"                                                                 \
  "local letters = {}\n"                                                \
  "for k in pairs(code) do letters[#letters + 1] = k end\n"             \
  "\n"                                                                  \
  "local idx, wpm, reveal = 1, 12, false\n"                             \
  "\n"                                                                  \
  "local function draw()\n"                                             \
  "  local ch = letters[idx]\n"                                         \
  "  mr.clear(mr.COLOR_BG)\n"                                           \
  "  mr.text(10, 8, \"Morse trainer\", mr.COLOR_TEXT, 15)\n"            \
  "  mr.text(310, 10, wpm .. \" wpm\", mr.COLOR_TEXT2, 10)\n"           \
  "  mr.text(160, 46, ch, mr.COLOR_ACCENT, 30)\n"                       \
  "  if reveal then\n"                                                  \
  "    mr.text(160, 86, code[ch], mr.COLOR_TEXT, 15)\n"                 \
  "  else\n"                                                            \
  "    mr.text(160, 86, \"click to reveal\", mr.COLOR_TEXT3, 10)\n"     \
  "  end\n"                                                             \
  "  mr.text(10, 118, \"click: next   turn: speed   hold: exit\",\n"    \
  "          mr.COLOR_TEXT3, 10)\n"                                     \
  "end\n"                                                               \
  "\n"                                                                  \
  "while true do\n"                                                     \
  "  draw()\n"                                                          \
  "  mr.flush()\n"                                                      \
  "  local ev = mr.poll_input()\n"                                      \
  "  if ev == \"long\" then mr.exit() end\n"                            \
  "  if ev == \"click\" then\n"                                         \
  "    if reveal then reveal = false; idx = idx % #letters + 1\n"       \
  "    else reveal = true end\n"                                        \
  "  end\n"                                                             \
  "  if ev == \"right\" then wpm = math.min(wpm + 1, 30) end\n"         \
  "  if ev == \"left\" then wpm = math.max(wpm - 1, 5) end\n"           \
  "  mr.sleep(120)\n"                                                   \
  "end\n"

#define SAMPLE_WATCH                                                    \
  "-- @type background\n"                                               \
  "-- @name Band watch\n"                                               \
  "-- @interval 500\n"                                                  \
  "\n"                                                                  \
  "local last = nil\n"                                                  \
  "\n"                                                                  \
  "function on_tick()\n"                                                \
  "  local rssi, snr = mr.get_rssi(), mr.get_snr()\n"                   \
  "  if last == nil then\n"                                             \
  "    mr.toast(\"watch: \" .. rssi .. \" dBuV\")\n"                     \
  "  end\n"                                                             \
  "  if last ~= nil and math.abs(rssi - last) >= 6 then\n"              \
  "    mr.toast(\"signal \" .. rssi .. \" dBuV\")\n"                    \
  "    mr.log(string.format(\"%d Hz rssi %d snr %d\", mr.get_freq(),\n" \
  "                      rssi, snr))\n"                                 \
  "  end\n"                                                             \
  "  last = rssi\n"                                                     \
  "end\n"

typedef struct
{
  const char *name;
  const char *body;
} sample_t;

static const sample_t g_samples[] =
{
  { "signal.lua", SAMPLE_SIGNAL },
  { "morse.lua",  SAMPLE_MORSE  },
  { "watch.lua",  SAMPLE_WATCH  },
};

#define NSAMPLES (int)(sizeof(g_samples) / sizeof(g_samples[0]))

static void seed_samples(void)
{
  char path[MR_FS_PATH_MAX];
  char trust[256];
  size_t o = 0;
  int i;

  /* 첫 부팅에만 심는다. 이미 .trust 가 있으면 사용자가 지운 파일을 되살리지
   * 않고, 고친 파일을 다시 신뢰 목록에 넣지도 않는다. */

  if (mr_fs_exists(TRUST_FILE))
    {
      return;
    }

  for (i = 0; i < NSAMPLES; i++)
    {
      snprintf(path, sizeof(path), MR_FS_ADDONS "/%s", g_samples[i].name);

      if (mr_fs_exists(path))
        {
          continue;
        }

      mr_fs_write(path, g_samples[i].body, strlen(g_samples[i].body));
    }

  /* 지금 파일 내용 그대로를 첫-party 목록에 적는다(사용자가 고치면 목록과
   * CRC가 달라져 서드파티로 취급된다). */

  for (i = 0; i < NSAMPLES; i++)
    {
      snprintf(path, sizeof(path), MR_FS_ADDONS "/%s", g_samples[i].name);

      uint32_t crc = mr_fs_crc(path);

      if (crc != 0 && o + 48 < sizeof(trust))
        {
          o += (size_t)snprintf(trust + o, sizeof(trust) - o, "%08lx %s\n",
                                (unsigned long)crc, g_samples[i].name);
        }
    }

  mr_fs_write(TRUST_FILE, trust, o);
}

/* ---- SMARTFS 포맷 ---- */

#ifndef MR_SIM
/* 아직 포맷되지 않은 SMART 블록 장치에 빈 루트 디렉터리를 만든다.
 * (apps/fsutils/mksmartfs 와 같은 순서: LLFORMAT → GETFORMAT →
 *  루트 섹터 할당 → 섹터 타입 기록) */

static int smartfs_format(const char *devpath)
{
  struct smart_format_s fmt;
  struct smart_read_write_s request;
  uint8_t type = SMARTFS_SECTOR_TYPE_DIR;
  int fd;
  int ret;

  fd = open(devpath, O_RDWR);
  if (fd < 0)
    {
      return -ENOENT;
    }

  ret = ioctl(fd, BIOC_LLFORMAT, (CONFIG_MTD_SMART_SECTOR_SIZE << 16));

  if (ret == OK)
    {
      ret = ioctl(fd, BIOC_GETFORMAT, (unsigned long)&fmt);
    }

  if (ret == OK)
    {
      request.offset = 0;
      request.count = 1;
      request.logsector = SMARTFS_ROOT_DIR_SECTOR;
      request.buffer = &type;

      if (ioctl(fd, BIOC_ALLOCSECT, SMARTFS_ROOT_DIR_SECTOR) !=
          SMARTFS_ROOT_DIR_SECTOR)
        {
          ret = -EIO;
        }
      else if (ioctl(fd, BIOC_WRITESECT, (unsigned long)&request) != OK)
        {
          ret = -EIO;
        }
    }

  close(fd);
  return ret;
}
#endif

/* ---- 마운트 ---- */

bool mr_fs_mount(void)
{
#ifdef MR_SIM
  if (mkdir(MR_FS_BASE, 0755) != 0 && errno != EEXIST)
    {
      return false;
    }
#else
  static bool mounted;

  if (!mounted)
    {
      if (mount("/dev/smart0", MR_FS_BASE, "smartfs", 0, NULL) != 0)
        {
          /* 아직 포맷 안 된 플래시면 한 번 포맷하고 다시 붙인다 */

          if (smartfs_format("/dev/smart0") != 0 ||
              mount("/dev/smart0", MR_FS_BASE, "smartfs", 0, NULL) != 0)
            {
              return false;
            }
        }

      mounted = true;
    }
#endif

  if (mr_fs_mkdir(MR_FS_ADDONS) != 0)
    {
      return false;
    }

  seed_samples();
  s_ready = true;
  return true;
}
