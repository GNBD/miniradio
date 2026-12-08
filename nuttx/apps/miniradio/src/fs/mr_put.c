/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 *
 * 시리얼 콘솔(115200)로 /flash 에 파일을 넣고 목록을 보는 작은 수신기.
 *
 *   mrput addons/hello.lua      ← 이 줄을 보내면 수신 시작
 *   -- @type app
 *   ...                          (파일 내용을 그대로 보낸다)
 *   mrend                       ← 이 줄에서 저장
 *
 *   mrls                        ← /flash/addons 목록
 *   mrdel addons/hello.lua      ← 삭제
 *
 * 터미널 프로그램(miniterm 등)에서 그대로 붙여넣으면 된다.
 * 경로는 /flash 안으로 제한한다.
 */
#include <nuttx/config.h>

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "mr_fs.h"

#ifndef MR_SIM

#define PUT_LINE  128
#define PUT_PATH  96

static void list_cb(void *arg, const char *name, uint32_t size, bool is_dir)
{
  (void)arg;

  if (is_dir)
    {
      printf("  %-24s <dir>\n", name);
    }
  else
    {
      printf("  %-24s %lu B\n", name, (unsigned long)size);
    }
}

static void put_list(void)
{
  printf("mrls: %s\n", MR_FS_ADDONS);
  mr_fs_list(MR_FS_ADDONS, list_cb, NULL, 32);
  fflush(stdout);
}

static void *put_reader(void *arg)
{
  char line[PUT_LINE];
  char path[PUT_PATH];
  int  n = 0;
  int  fd = -1;
  int  total = 0;
  bool collecting = false;

  (void)arg;

  printf("mrput: ready (mrput <path> ... mrend / mrls / mrdel <path>)\n");

  for (;;)
    {
      char c;
      ssize_t r = read(STDIN_FILENO, &c, 1);

      if (r <= 0)
        {
          usleep(50000);
          continue;
        }

      if (c == '\r')
        {
          continue;
        }

      if (c != '\n')
        {
          if (n < (int)sizeof(line) - 1)
            {
              line[n++] = c;
            }

          continue;
        }

      line[n] = 0;
      n = 0;

      if (collecting)
        {
          if (strcmp(line, "mrend") == 0)
            {
              close(fd);
              fd = -1;
              collecting = false;
              printf("mrput: saved %s (%d bytes)\n", path, total);
              fflush(stdout);
              continue;
            }

          if (fd >= 0)
            {
              size_t len = strlen(line);

              if (write(fd, line, len) == (ssize_t)len &&
                  write(fd, "\n", 1) == 1)
                {
                  total += (int)len + 1;
                }
            }

          continue;
        }

      if (strncmp(line, "mrput ", 6) == 0)
        {
          char full[PUT_PATH];

          if (mr_fs_resolve(line + 6, full, sizeof(full)) == NULL)
            {
              printf("mrput: path must stay inside /flash\n");
              fflush(stdout);
              continue;
            }

          fd = open(full, O_WRONLY | O_CREAT | O_TRUNC, 0644);

          if (fd < 0)
            {
              printf("mrput: cannot open %s\n", full);
              fflush(stdout);
              continue;
            }

          snprintf(path, sizeof(path), "%s", full);
          total = 0;
          collecting = true;
          printf("mrput: receiving %s (end with mrend)\n", full);
        }
      else if (strcmp(line, "mrls") == 0)
        {
          put_list();
        }
      else if (strncmp(line, "mrdel ", 6) == 0)
        {
          char full[PUT_PATH];

          if (mr_fs_resolve(line + 6, full, sizeof(full)) == NULL ||
              mr_fs_remove(full) != 0)
            {
              printf("mrdel: failed\n");
            }
          else
            {
              printf("mrdel: removed %s\n", full);
            }

          fflush(stdout);
        }
    }

  return NULL;
}

void mr_put_start(void)
{
  pthread_t tid;
  pthread_attr_t attr;

  pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, 4096);
  pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);

  if (pthread_create(&tid, &attr, put_reader, NULL) != 0)
    {
      printf("mrput: thread start failed\n");
    }

  pthread_attr_destroy(&attr);
}

#else /* MR_SIM */

void mr_put_start(void)
{
}

#endif
