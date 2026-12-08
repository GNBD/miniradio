/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 */
#include <stdio.h>
#include <string.h>
#include <pthread.h>
#include <time.h>
#include <errno.h>

#include "mr_gfx.h"
#include "mr_theme.h"
#include "mr_radio.h"
#include "mr_keyboard.h"

#define KB_MAX_KEYS 40

typedef enum
{
  K_CHAR = 0,
  K_SHIFT,
  K_LAYER,
  K_BACK,
  K_SPACE,
  K_DONE,
  K_CANCEL
} kb_kind_t;

typedef struct
{
  char      label[8];
  kb_kind_t kind;
  char      ch;
  int       x, y, w, h;
} kb_key_t;

static struct
{
  bool        active;
  char        title[40];
  char        text[MR_KB_TEXT_MAX + 1];
  int         len;
  bool        shift;
  uint8_t     layer;          /* 0 = abc, 1 = 123 */
  int         sel;
  mr_kb_mode_t mode;
  mr_kb_done_cb cb;
  void       *cb_arg;
} s_kb;

static kb_key_t s_keys[KB_MAX_KEYS];
static int s_nkeys;

/* ---- Lua 블로킹 요청 ---- */

static pthread_mutex_t s_pm = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  s_pc = PTHREAD_COND_INITIALIZER;
static bool     s_pending;
static bool     s_prompt_done;
static bool     s_prompt_ok;
static char     s_prompt_title[40];
static char     s_prompt_initial[MR_KB_TEXT_MAX + 1];
static bool     s_prompt_password;
static char     s_prompt_result[MR_KB_TEXT_MAX + 1];

/* ---- 키 배치 ---- */

static void add_key(const char *label, kb_kind_t kind, char ch,
                    int x, int y, int w)
{
  if (s_nkeys >= KB_MAX_KEYS)
    {
      return;
    }

  kb_key_t *k = &s_keys[s_nkeys++];

  snprintf(k->label, sizeof(k->label), "%s", label);
  k->kind = kind;
  k->ch = ch;
  k->x = x;
  k->y = y;
  k->w = w;
  k->h = 22;
}

static void add_chars(const char *chars, int y, int x0, int w, int gap)
{
  for (int i = 0; chars[i] != 0; i++)
    {
      char up = chars[i];

      if (s_kb.shift && up >= 'a' && up <= 'z')
        {
          up = (char)(up - 'a' + 'A');
        }

      char lbl[2] = { up, 0 };
      add_key(lbl, K_CHAR, up, x0 + i * (w + gap), y, w);
    }
}

static void build_keys(void)
{
  s_nkeys = 0;

  if (s_kb.layer == 0)
    {
      add_chars("qwertyuiop", 44, 1, 30, 2);
      add_chars("asdfghjkl", 69, 17, 30, 2);

      add_key("Sh", K_SHIFT, 0, 7, 94, 40);
      add_chars("zxcvbnm", 94, 49, 30, 2);
      add_key("<x", K_BACK, 0, 262, 94, 40);

      add_key("123", K_LAYER, 0, 9, 119, 36);
      add_key("space", K_SPACE, ' ', 47, 119, 128);
      add_key(".", K_CHAR, '.', 177, 119, 30);
      add_key("OK", K_DONE, 0, 209, 119, 56);
      add_key("X", K_CANCEL, 0, 267, 119, 44);
    }
  else
    {
      add_chars("1234567890", 44, 1, 30, 2);
      add_chars("!@#$%^&*()", 69, 1, 30, 2);

      add_key("abc", K_LAYER, 0, 7, 94, 40);
      add_chars("-_=+[]/", 94, 49, 28, 2);
      add_key("<x", K_BACK, 0, 262, 94, 40);

      add_key("ABC", K_LAYER, 0, 9, 119, 36);
      add_key("space", K_SPACE, ' ', 47, 119, 128);
      add_key(".", K_CHAR, '.', 177, 119, 30);
      add_key("OK", K_DONE, 0, 209, 119, 56);
      add_key("X", K_CANCEL, 0, 267, 119, 44);
    }

  if (s_kb.sel >= s_nkeys)
    {
      s_kb.sel = s_nkeys - 1;
    }

  if (s_kb.sel < 0)
    {
      s_kb.sel = 0;
    }
}

/* ---- 열기/닫기 ---- */

static void kb_start(const char *title, const char *initial, mr_kb_mode_t mode,
                     mr_kb_done_cb cb, void *arg)
{
  memset(&s_kb, 0, sizeof(s_kb));

  snprintf(s_kb.title, sizeof(s_kb.title), "%s", title ? title : "Input");
  snprintf(s_kb.text, sizeof(s_kb.text), "%s", initial ? initial : "");
  s_kb.len = (int)strlen(s_kb.text);
  s_kb.mode = mode;
  s_kb.cb = cb;
  s_kb.cb_arg = arg;
  s_kb.layer = (mode == MR_KB_NUMBER) ? 1 : 0;
  s_kb.sel = 0;
  s_kb.active = true;

  build_keys();
}

void mr_keyboard_open(const char *title, const char *initial,
                      mr_kb_mode_t mode, mr_kb_done_cb cb, void *arg)
{
  if (s_kb.active)
    {
      return;
    }

  kb_start(title, initial, mode, cb, arg);
}

void mr_keyboard_close(bool ok)
{
  mr_kb_done_cb cb = s_kb.cb;
  void *arg = s_kb.cb_arg;
  char out[MR_KB_TEXT_MAX + 1];

  snprintf(out, sizeof(out), "%s", s_kb.text);

  s_kb.active = false;
  s_kb.cb = NULL;
  s_kb.cb_arg = NULL;

  if (cb != NULL)
    {
      cb(ok, out, arg);
    }
}

bool mr_keyboard_active(void)
{
  return s_kb.active;
}

const char *mr_keyboard_text(void)
{
  return s_kb.text;
}

/* ---- 입력 ---- */

static void insert_char(char c)
{
  if (s_kb.len >= MR_KB_TEXT_MAX)
    {
      return;
    }

  s_kb.text[s_kb.len++] = c;
  s_kb.text[s_kb.len] = 0;
}

static void backspace(void)
{
  if (s_kb.len <= 0)
    {
      return;
    }

  s_kb.text[--s_kb.len] = 0;
}

static void press(void)
{
  kb_key_t *k = &s_keys[s_kb.sel];

  switch (k->kind)
    {
      case K_CHAR:
        insert_char(k->ch);
        break;

      case K_SPACE:
        insert_char(' ');
        break;

      case K_SHIFT:
        s_kb.shift = !s_kb.shift;
        build_keys();
        break;

      case K_LAYER:
        s_kb.layer = (uint8_t)(s_kb.layer == 0 ? 1 : 0);
        s_kb.shift = false;
        build_keys();
        break;

      case K_BACK:
        backspace();
        break;

      case K_DONE:
        mr_keyboard_close(true);
        break;

      case K_CANCEL:
        mr_keyboard_close(false);
        break;

      default:
        break;
    }
}

void mr_keyboard_input(int delta, int action)
{
  if (!s_kb.active)
    {
      return;
    }

  if (action == 1)
    {
      press();
      return;
    }

  if (action == 2)
    {
      backspace();
      return;
    }

  if (delta == 0)
    {
      return;
    }

  {
    int step = delta > 0 ? 1 : -1;
    int n = delta > 0 ? delta : -delta;

    if (n > 64)
      {
        n = 64;
      }

    for (int i = 0; i < n; i++)
      {
        s_kb.sel += step;

        if (s_kb.sel < 0)
          {
            s_kb.sel = s_nkeys - 1;
          }

        if (s_kb.sel >= s_nkeys)
          {
            s_kb.sel = 0;
          }
      }
  }
}

/* ---- 그리기 ---- */

static void draw_field(const mr_theme_t *t)
{
  char shown[MR_KB_TEXT_MAX + 1];
  const mr_font_t *f = &mr_font_body;
  int maxw = MR_W - 34;
  int n;

  mr_text(8, 6, &mr_font_tiny, s_kb.title, t->text2);

  mr_fill_round(6, 18, MR_W - 12, 22, 8, t->card2);
  mr_stroke_round(6, 18, MR_W - 12, 22, 8, t->line);

  if (s_kb.mode == MR_KB_PASSWORD)
    {
      n = s_kb.len;

      if (n > MR_KB_TEXT_MAX)
        {
          n = MR_KB_TEXT_MAX;
        }

      for (int i = 0; i < n; i++)
        {
          shown[i] = '*';
        }

      shown[n] = 0;
    }
  else
    {
      snprintf(shown, sizeof(shown), "%s", s_kb.text);
    }

  /* 폭을 넘으면 뒤쪽을 보여 준다 */
  {
    char *p = shown;

    while (*p != 0 && mr_text_w(f, p) > maxw)
      {
        p++;
      }

    if (*p != 0)
      {
        int y = 20;
        mr_text(13, y, f, p, t->text);
      }
    else
      {
        mr_text(13, 20, f, "", t->text);
      }
  }

  if (s_kb.mode == MR_KB_PASSWORD)
    {
      int w = mr_text_w(f, shown);

      if (w > maxw) w = maxw;
      mr_fill(14 + w, 21, 1, (mr_text_h(f) > 12 ? mr_text_h(f) : 12) - 2,
              t->accent);
    }
  else
    {
      int w = mr_text_w(f, shown);
      int x = 13 + w;

      if (x > MR_W - 14) x = MR_W - 14;
      mr_fill(x, 21, 1, (mr_text_h(f) > 12 ? mr_text_h(f) : 12) - 2,
              t->accent);
    }
}

static void draw_key(const mr_theme_t *t, const kb_key_t *k, bool sel)
{
  uint16_t bg;
  uint16_t fg;

  if (sel)
    {
      bg = t->accent;
      fg = t->on_accent;
    }
  else if (k->kind == K_DONE)
    {
      bg = t->accent_dim;
      fg = t->accent;
    }
  else if (k->kind == K_CANCEL)
    {
      bg = t->card2;
      fg = t->red;
    }
  else if (k->kind == K_SHIFT && s_kb.shift)
    {
      bg = t->accent;
      fg = t->on_accent;
    }
  else
    {
      bg = t->card2;
      fg = t->text;
    }

  mr_fill_round(k->x, k->y, k->w, k->h, 6, bg);

  if (!sel)
    {
      mr_stroke_round(k->x, k->y, k->w, k->h, 6, t->line);
    }

  {
    const mr_font_t *f = (k->kind == K_CHAR || k->kind == K_SPACE)
                           ? &mr_font_bodyb : &mr_font_tiny;
    int tw = mr_text_w(f, k->label);
    int tx = k->x + (k->w - tw) / 2;
    int ty = k->y + (k->h - mr_text_h(f)) / 2 - 1;

    mr_text(tx, ty, f, k->label, fg);
  }
}

void mr_keyboard_draw(void)
{
  const mr_theme_t *t = mr_theme(mr_cfg.theme);

  build_keys();

  mr_fill(0, 0, MR_W, MR_H, t->bg);
  draw_field(t);

  for (int i = 0; i < s_nkeys; i++)
    {
      draw_key(t, &s_keys[i], i == s_kb.sel);
    }

  mr_text_c(MR_W / 2, 148, &mr_font_tiny,
            "turn: move   press: type   hold: delete", t->text3);
}

/* ---- Lua 프롬프트 ---- */

static void prompt_cb(bool ok, const char *text, void *arg)
{
  (void)arg;

  pthread_mutex_lock(&s_pm);
  snprintf(s_prompt_result, sizeof(s_prompt_result), "%s", ok ? text : "");
  s_prompt_ok = ok;
  s_prompt_done = true;
  s_pending = false;
  pthread_cond_broadcast(&s_pc);
  pthread_mutex_unlock(&s_pm);
}

bool mr_keyboard_prompt_pending(void)
{
  bool v;

  pthread_mutex_lock(&s_pm);
  v = s_pending && !s_prompt_done;
  pthread_mutex_unlock(&s_pm);
  return v;
}

bool mr_keyboard_prompt_pending_open(void)
{
  char title[40];
  char initial[MR_KB_TEXT_MAX + 1];
  bool pass;
  bool start = false;

  pthread_mutex_lock(&s_pm);

  if (s_kb.active)
    {
      pthread_mutex_unlock(&s_pm);
      return false;
    }

  if (s_pending && !s_prompt_done)
    {
      snprintf(title, sizeof(title), "%s", s_prompt_title);
      snprintf(initial, sizeof(initial), "%s", s_prompt_initial);
      pass = s_prompt_password;
      start = true;
    }

  pthread_mutex_unlock(&s_pm);

  if (start)
    {
      kb_start(title, initial, pass ? MR_KB_PASSWORD : MR_KB_TEXT,
               prompt_cb, NULL);
      return true;
    }

  return false;
}

bool mr_keyboard_prompt_blocking(const char *title, const char *initial,
                                 bool password, char *out, size_t len,
                                 uint32_t timeout_ms)
{
  struct timespec ts;
  bool ok = false;

  pthread_mutex_lock(&s_pm);

  if (s_pending && !s_prompt_done)
    {
      pthread_mutex_unlock(&s_pm);
      return false;
    }

  snprintf(s_prompt_title, sizeof(s_prompt_title), "%s", title ? title : "Input");
  snprintf(s_prompt_initial, sizeof(s_prompt_initial), "%s",
           initial ? initial : "");
  s_prompt_password = password;
  s_prompt_result[0] = 0;
  s_prompt_ok = false;
  s_prompt_done = false;
  s_pending = true;

  clock_gettime(CLOCK_REALTIME, &ts);
  ts.tv_sec += (time_t)(timeout_ms / 1000);
  ts.tv_nsec += (long)((timeout_ms % 1000) * 1000000L);
  if (ts.tv_nsec >= 1000000000L)
    {
      ts.tv_sec++;
      ts.tv_nsec -= 1000000000L;
    }

  while (!s_prompt_done)
    {
      int rc = pthread_cond_timedwait(&s_pc, &s_pm, &ts);

      if (rc == ETIMEDOUT)
        {
          break;
        }
    }

  if (s_prompt_done && s_prompt_ok)
    {
      snprintf(out, len, "%s", s_prompt_result);
      ok = true;
    }

  s_pending = false;
  s_prompt_done = false;

  pthread_mutex_unlock(&s_pm);
  return ok;
}
