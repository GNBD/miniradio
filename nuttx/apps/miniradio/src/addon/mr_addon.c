/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 *
 * 애드온 목록·실행 관리.
 */
#include <nuttx/config.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mr_addon.h"
#include "mr_lua.h"
#include "mr_fs.h"
#include "mr_ui.h"
#include "mr_radio.h"
#include "mr_store.h"

static mr_addon_t s_list[MR_ADDON_MAX];
static int        s_count;

/* ---- 헤더 해석 ---- */

static bool starts_with(const char *s, const char *prefix)
{
  return strncmp(s, prefix, strlen(prefix)) == 0;
}

static void parse_header(const char *text, mr_addon_t *a)
{
  const char *p = text;
  bool saw_type = false;
  bool has_on_tick = strstr(text, "on_tick") != NULL;

  a->type = MR_ADDON_APP;
  a->interval = 250;

  for (; *p != 0; )
    {
      const char *nl = strchr(p, '\n');
      size_t len = (nl != NULL) ? (size_t)(nl - p) : strlen(p);
      char line[96];

      if (len >= sizeof(line))
        {
          len = sizeof(line) - 1;
        }

      memcpy(line, p, len);
      line[len] = 0;

      /* 헤더는 파일 앞부분의 주석에서만 찾는다 */

      if (!starts_with(line, "--"))
        {
          break;
        }

      {
        char *at = strstr(line, "@type");

        if (at != NULL)
          {
            char *v = at + 5;

            while (*v == ':' || *v == ' ' || *v == '\t')
              {
                v++;
              }

            if (starts_with(v, "background") || starts_with(v, "service"))
              {
                a->type = MR_ADDON_BACKGROUND;
                saw_type = true;
              }
            else if (starts_with(v, "app"))
              {
                a->type = MR_ADDON_APP;
                saw_type = true;
              }
          }

        at = strstr(line, "@name");

        if (at != NULL)
          {
            char *v = at + 5;

            while (*v == ':' || *v == ' ' || *v == '\t')
              {
                v++;
              }

            if (*v != 0)
              {
                snprintf(a->name, sizeof(a->name), "%s", v);
              }
          }

        at = strstr(line, "@interval");

        if (at != NULL)
          {
            int ms = atoi(at + 9);

            if (ms >= 50 && ms <= 60000)
              {
                a->interval = (uint32_t)ms;
              }
          }
      }

      if (nl == NULL)
        {
          break;
        }

      p = nl + 1;
    }

  /* 선언이 없어도 on_tick()이 있으면 백그라운드형으로 본다 */

  if (!saw_type && has_on_tick)
    {
      a->type = MR_ADDON_BACKGROUND;
    }
}

static void strip_ext(char *s)
{
  size_t n = strlen(s);

  if (n > 4 && strcmp(s + n - 4, ".lua") == 0)
    {
      s[n - 4] = 0;
    }
}

/* ---- 목록 ---- */

typedef struct
{
  int n;
} scan_acc_t;

static void scan_cb(void *arg, const char *name, uint32_t size, bool is_dir)
{
  scan_acc_t *acc = (scan_acc_t *)arg;
  mr_addon_t *a;
  char path[MR_FS_PATH_MAX];
  char *buf;
  int len;

  if (is_dir || acc->n >= MR_ADDON_MAX)
    {
      return;
    }

  {
    size_t n = strlen(name);

    if (n <= 4 || strcmp(name + n - 4, ".lua") != 0)
      {
        return;
      }
  }

  a = &s_list[acc->n];
  memset(a, 0, sizeof(*a));
  snprintf(a->file, sizeof(a->file), "%s", name);
  snprintf(a->name, sizeof(a->name), "%s", name);
  strip_ext(a->name);
  a->size = size;
  a->interval = 250;
  a->slot = -1;

  snprintf(path, sizeof(path), MR_FS_ADDONS "/%s", name);

  buf = malloc(1024);

  if (buf != NULL)
    {
      len = mr_fs_read(path, buf, 1024);

      if (len > 0)
        {
          parse_header(buf, a);
        }

      free(buf);
    }

  a->trusted = mr_fs_is_trusted(path);
  a->enabled = (a->type == MR_ADDON_BACKGROUND) &&
               mr_fs_service_enabled(name);

  acc->n++;
}

int mr_addon_scan(void)
{
  scan_acc_t acc;

  acc.n = 0;
  s_count = 0;

  if (!mr_fs_ready())
    {
      return 0;
    }

  mr_fs_list(MR_FS_ADDONS, scan_cb, &acc, MR_ADDON_MAX);
  s_count = acc.n;
  return s_count;
}

int mr_addon_count(void)
{
  return s_count;
}

const mr_addon_t *mr_addon_at(int idx)
{
  if (idx < 0 || idx >= s_count)
    {
      return NULL;
    }

  return &s_list[idx];
}

int mr_addon_find(const char *file)
{
  int i;

  for (i = 0; i < s_count; i++)
    {
      if (strcmp(s_list[i].file, file) == 0)
        {
          return i;
        }
    }

  return -1;
}

/* ---- 권한 ---- */

static bool allowed(const mr_addon_t *a)
{
  if (a->trusted)
    {
      return true;
    }

  if (!mr_cfg.unknown_sources)
    {
      mr_ui_toast("Unknown sources is off");
      return false;
    }

  return true;
}

/* ---- 백그라운드 ---- */

static bool start_service(int idx)
{
  mr_addon_t *a = &s_list[idx];
  char path[MR_FS_PATH_MAX];
  int slot = -1;
  int i;

  for (i = 0; i < MR_LUA_MAX_SERVICES; i++)
    {
      if (!mr_lua_service_running(i) && a->slot != i)
        {
          slot = i;
          break;
        }
    }

  if (slot < 0)
    {
      mr_ui_toast("service limit (%d)", MR_LUA_MAX_SERVICES);
      return false;
    }

  snprintf(path, sizeof(path), MR_FS_ADDONS "/%s", a->file);

  if (!mr_lua_service_start(slot, path, a->name, a->interval,
                            mr_cfg.root_enabled))
    {
      mr_ui_toast("cannot start %s", a->name);
      return false;
    }

  mr_fs_set_service_enabled(a->file, true);
  a->enabled = true;
  a->slot = (int8_t)slot;
  return true;
}

static void stop_service(int idx)
{
  mr_addon_t *a = &s_list[idx];

  if (a->slot >= 0)
    {
      mr_lua_service_stop(a->slot);
      a->slot = -1;
    }

  mr_fs_set_service_enabled(a->file, false);
  a->enabled = false;
}

void mr_addon_boot_services(void)
{
  int i;

  mr_addon_scan();

  for (i = 0; i < s_count; i++)
    {
      if (s_list[i].type == MR_ADDON_BACKGROUND && s_list[i].enabled)
        {
          if (!allowed(&s_list[i]))
            {
              mr_fs_set_service_enabled(s_list[i].file, false);
              s_list[i].enabled = false;
              continue;
            }

          if (!start_service(i))
            {
              mr_fs_set_service_enabled(s_list[i].file, false);
              s_list[i].enabled = false;
            }
        }
    }
}

/* ---- 실행형 ---- */

bool mr_addon_launch(int idx)
{
  const mr_addon_t *a;

  if (idx < 0 || idx >= s_count)
    {
      return false;
    }

  a = &s_list[idx];

  if (!allowed(a))
    {
      return false;
    }

  if (a->type == MR_ADDON_BACKGROUND)
    {
      if (a->enabled)
        {
          stop_service(idx);
          mr_ui_toast("%s off", a->name);
        }
      else
        {
          if (start_service(idx))
            {
              mr_ui_toast("%s on", a->name);
            }
        }

      return false;
    }

  {
    char path[MR_FS_PATH_MAX];

    snprintf(path, sizeof(path), MR_FS_ADDONS "/%s", a->file);

    if (!mr_lua_app_start(path, a->name, mr_cfg.root_enabled))
      {
        mr_ui_toast("cannot start %s", a->name);
        return false;
      }
  }

  return true;
}

bool mr_addon_app_active(void)
{
  return mr_lua_app_running();
}

void mr_addon_app_request_exit(void)
{
  mr_lua_app_stop();
}

void mr_addon_app_input(mr_in_ev_t ev)
{
  mr_lua_app_input(ev);
}

const char *mr_addon_app_title(void)
{
  return mr_lua_app_name();
}

/* ---- 주기 작업 ---- */

void mr_addon_tick(uint32_t now_ms)
{
  (void)now_ms;

  mr_lua_app_pump();
  mr_lua_services_pump();

  /* 오류로 멈춘 서비스는 꺼진 것으로 표시한다 */

  {
    int i;

    for (i = 0; i < s_count; i++)
      {
        if (s_list[i].type == MR_ADDON_BACKGROUND && s_list[i].enabled)
          {
            if (s_list[i].slot < 0 ||
                !mr_lua_service_running(s_list[i].slot))
              {
                mr_fs_set_service_enabled(s_list[i].file, false);
                s_list[i].enabled = false;
                s_list[i].slot = -1;
              }
          }
      }
  }
}
