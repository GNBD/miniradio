/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 *
 * 미니 그래픽 엔진 구현. OS 의존성 없음(표준 C만).
 */
#include <string.h>
#include <math.h>

#include "mr_gfx.h"

static uint16_t *g_fb;
static int16_t   g_dx0, g_dy0, g_dx1, g_dy1;   /* [x0,y0) .. [x1,y1) */

/* 그리기 클리핑 사각형 (메뉴 슬라이드 애니메이션에 쓴다) */
static int16_t   g_cx0, g_cy0, g_cx1, g_cy1;

/* 둥근 모서리 커버리지 [r][y][x] – 초기화 때 한 번 계산한다. */
static uint8_t g_corner[17][17][17];

uint16_t mr_rgb(uint8_t r, uint8_t g, uint8_t b)
{
  return (uint16_t)((((uint16_t)(r & 0xF8)) << 8) |
                    (((uint16_t)(g & 0xFC)) << 3) |
                    ((uint16_t)(b >> 3)));
}

static inline uint8_t mr_r5(uint16_t c) { return (uint8_t)((c >> 11) & 0x1F); }
static inline uint8_t mr_g6(uint16_t c) { return (uint8_t)((c >> 5) & 0x3F); }
static inline uint8_t mr_b5(uint16_t c) { return (uint8_t)(c & 0x1F); }

static inline uint16_t mr_pack(uint16_t r, uint16_t g, uint16_t b)
{
  return (uint16_t)(((r & 0x1F) << 11) | ((g & 0x3F) << 5) | (b & 0x1F));
}

uint16_t mr_blend(uint16_t dst, uint16_t src, uint8_t a)
{
  uint16_t dr, dg, db, sr, sg, sb;

  if (a == 0)
    {
      return dst;
    }

  if (a == 255)
    {
      return src;
    }

  dr = mr_r5(dst);
  dg = mr_g6(dst);
  db = mr_b5(dst);
  sr = mr_r5(src);
  sg = mr_g6(src);
  sb = mr_b5(src);

  dr = (uint16_t)((dr * (255 - a) + sr * a) / 255);
  dg = (uint16_t)((dg * (255 - a) + sg * a) / 255);
  db = (uint16_t)((db * (255 - a) + sb * a) / 255);
  return mr_pack(dr, dg, db);
}

uint16_t mr_mix(uint16_t a, uint16_t b, uint8_t t)
{
  return mr_blend(a, b, t);
}

uint16_t mr_scale(uint16_t c, uint16_t num, uint16_t den)
{
  if (den == 0)
    {
      return c;
    }

  return mr_pack((uint16_t)(mr_r5(c) * num / den),
                 (uint16_t)(mr_g6(c) * num / den),
                 (uint16_t)(mr_b5(c) * num / den));
}

void mr_gfx_init(uint16_t *fb)
{
  int r, y, x;

  g_fb = fb;
  g_cx0 = 0;
  g_cy0 = 0;
  g_cx1 = MR_W;
  g_cy1 = MR_H;
  for (r = 0; r <= 16; r++)
    {
      for (y = 0; y < 17; y++)
        {
          for (x = 0; x < 17; x++)
            {
              float dx = (float)(r - x) - 0.5f;
              float dy = (float)(r - y) - 0.5f;
              float d  = sqrtf(dx * dx + dy * dy);
              float a  = (float)r - d + 0.5f;

              if (a < 0.0f)
                {
                  a = 0.0f;
                }
              else if (a > 1.0f)
                {
                  a = 1.0f;
                }

              g_corner[r][y][x] = (uint8_t)(a * 255.0f);
            }
        }
    }

  mr_gfx_dirty_all();
}

void mr_gfx_dirty(int x, int y, int w, int h)
{
  if (w <= 0 || h <= 0)
    {
      return;
    }

  int x1 = x + w;
  int y1 = y + h;

  if (x < 0) x = 0;
  if (y < 0) y = 0;
  if (x1 > MR_W) x1 = MR_W;
  if (y1 > MR_H) y1 = MR_H;
  if (x >= x1 || y >= y1)
    {
      return;
    }

  if (g_dx0 >= g_dx1)
    {
      g_dx0 = (int16_t)x;
      g_dy0 = (int16_t)y;
      g_dx1 = (int16_t)x1;
      g_dy1 = (int16_t)y1;
      return;
    }

  if (x < g_dx0) g_dx0 = (int16_t)x;
  if (y < g_dy0) g_dy0 = (int16_t)y;
  if (x1 > g_dx1) g_dx1 = (int16_t)x1;
  if (y1 > g_dy1) g_dy1 = (int16_t)y1;
}

void mr_gfx_dirty_all(void)
{
  g_dx0 = 0;
  g_dy0 = 0;
  g_dx1 = MR_W;
  g_dy1 = MR_H;
}

int mr_gfx_take_dirty(int *x, int *y, int *w, int *h)
{
  if (g_dx0 >= g_dx1 || g_dy0 >= g_dy1)
    {
      return 0;
    }

  *x = g_dx0;
  *y = g_dy0;
  *w = g_dx1 - g_dx0;
  *h = g_dy1 - g_dy0;

  g_dx0 = (int16_t)MR_W;
  g_dy0 = (int16_t)MR_H;
  g_dx1 = (int16_t)MR_W;
  g_dy1 = (int16_t)MR_H;
  return 1;
}

void mr_gfx_clear(uint16_t c)
{
  int i;

  for (i = 0; i < MR_W * MR_H; i++)
    {
      g_fb[i] = c;
    }

  mr_gfx_dirty_all();
}

void mr_pixel(int x, int y, uint16_t c)
{
  if (x < g_cx0 || y < g_cy0 || x >= g_cx1 || y >= g_cy1)
    {
      return;
    }

  g_fb[y * MR_W + x] = c;
  mr_gfx_dirty(x, y, 1, 1);
}

void mr_fill(int x, int y, int w, int h, uint16_t c)
{
  mr_fill_a(x, y, w, h, c, 255);
}

void mr_fill_a(int x, int y, int w, int h, uint16_t c, uint8_t alpha)
{
  int x1 = x + w;
  int y1 = y + h;
  int xx, yy;

  if (x < g_cx0) x = g_cx0;
  if (y < g_cy0) y = g_cy0;
  if (x1 > g_cx1) x1 = g_cx1;
  if (y1 > g_cy1) y1 = g_cy1;
  if (x >= x1 || y >= y1 || alpha == 0)
    {
      return;
    }

  if (alpha == 255)
    {
      for (yy = y; yy < y1; yy++)
        {
          uint16_t *row = &g_fb[yy * MR_W];

          for (xx = x; xx < x1; xx++)
            {
              row[xx] = c;
            }
        }
    }
  else
    {
      for (yy = y; yy < y1; yy++)
        {
          uint16_t *row = &g_fb[yy * MR_W];

          for (xx = x; xx < x1; xx++)
            {
              row[xx] = mr_blend(row[xx], c, alpha);
            }
        }
    }

  mr_gfx_dirty(x, y, x1 - x, y1 - y);
}

void mr_fill_round(int x, int y, int w, int h, int r, uint16_t c)
{
  mr_fill_round_a(x, y, w, h, r, c, 255);
}

void mr_fill_round_a(int x, int y, int w, int h, int r, uint16_t c,
                     uint8_t alpha)
{
  int dy, dx;

  if (w <= 0 || h <= 0)
    {
      return;
    }

  if (r < 0) r = 0;
  if (r > 16) r = 16;
  if (r * 2 > w) r = w / 2;
  if (r * 2 > h) r = h / 2;

  if (r == 0)
    {
      mr_fill_a(x, y, w, h, c, alpha);
      return;
    }

  /* 가운데와 위/아래 띠 */

  mr_fill_a(x + r, y, w - 2 * r, h, c, alpha);
  mr_fill_a(x, y + r, r, h - 2 * r, c, alpha);
  mr_fill_a(x + w - r, y + r, r, h - 2 * r, c, alpha);

  /* 네 모서리 */

  for (dy = 0; dy < r; dy++)
    {
      for (dx = 0; dx < r; dx++)
        {
          uint8_t a = g_corner[r][dy][dx];

          if (a == 0)
            {
              continue;
            }

          if (alpha != 255)
            {
              a = (uint8_t)((a * alpha) / 255);
            }

          {
            int px[4];
            int py[4];
            int i;

            px[0] = x + dx;
            py[0] = y + dy;
            px[1] = x + w - 1 - dx;
            py[1] = y + dy;
            px[2] = x + dx;
            py[2] = y + h - 1 - dy;
            px[3] = x + w - 1 - dx;
            py[3] = y + h - 1 - dy;

            for (i = 0; i < 4; i++)
              {
                if (px[i] < g_cx0 || py[i] < g_cy0 ||
                    px[i] >= g_cx1 || py[i] >= g_cy1)
                  {
                    continue;
                  }

                g_fb[py[i] * MR_W + px[i]] =
                  mr_blend(g_fb[py[i] * MR_W + px[i]], c, a);
              }
          }
        }
    }

  mr_gfx_dirty(x, y, w, h);
}

void mr_stroke_round(int x, int y, int w, int h, int r, uint16_t c)
{
  int dy, dx;

  if (w < 2 || h < 2)
    {
      return;
    }

  if (r > 16) r = 16;
  if (r * 2 > w) r = w / 2;
  if (r * 2 > h) r = h / 2;

  /* 직선부 */

  mr_hline(x + r, y, w - 2 * r, c);
  mr_hline(x + r, y + h - 1, w - 2 * r, c);
  mr_vline(x, y + r, h - 2 * r, c);
  mr_vline(x + w - 1, y + r, h - 2 * r, c);

  /* 모서리 링: 바깥 커버리지에서 안쪽 커버리지를 뺀 만큼 */

  for (dy = 0; dy < r; dy++)
    {
      for (dx = 0; dx < r; dx++)
        {
          int a_out = g_corner[r][dy][dx];
          int a_in  = 0;
          int a;
          int px[4];
          int py[4];
          int i;

          if (dy >= 1 && dx >= 1 && r >= 1)
            {
              a_in = g_corner[r - 1 > 16 ? 16 : r - 1][dy - 1][dx - 1];
            }

          a = a_out - a_in;

          if (a <= 24)
            {
              continue;
            }

          if (a > 255) a = 255;

          px[0] = x + dx;
          py[0] = y + dy;
          px[1] = x + w - 1 - dx;
          py[1] = y + dy;
          px[2] = x + dx;
          py[2] = y + h - 1 - dy;
          px[3] = x + w - 1 - dx;
          py[3] = y + h - 1 - dy;

          for (i = 0; i < 4; i++)
            {
              if (px[i] < g_cx0 || py[i] < g_cy0 ||
                  px[i] >= g_cx1 || py[i] >= g_cy1)
                {
                  continue;
                }

              g_fb[py[i] * MR_W + px[i]] =
                mr_blend(g_fb[py[i] * MR_W + px[i]], c, (uint8_t)a);
            }
        }
    }

  mr_gfx_dirty(x, y, w, h);
}

void mr_grad_v(int x, int y, int w, int h, uint16_t top, uint16_t bot)
{
  int i;

  if (h <= 0)
    {
      return;
    }

  for (i = 0; i < h; i++)
    {
      uint16_t c = mr_blend(top, bot, (uint8_t)((i * 255) / (h > 1 ? h - 1 : 1)));

      mr_fill(x, y + i, w, 1, c);
    }
}

void mr_grad_h(int x, int y, int w, int h, uint16_t left, uint16_t right)
{
  int i;

  for (i = 0; i < w; i++)
    {
      uint16_t c = mr_blend(left, right,
                           (uint8_t)((i * 255) / (w > 1 ? w - 1 : 1)));

      mr_fill(x + i, y, 1, h, c);
    }
}

void mr_hline(int x, int y, int w, uint16_t c)
{
  mr_fill(x, y, w, 1, c);
}

void mr_vline(int x, int y, int h, uint16_t c)
{
  mr_fill(x, y, 1, h, c);
}

void mr_line(int x0, int y0, int x1, int y1, uint16_t c)
{
  int dx = (x1 > x0) ? (x1 - x0) : (x0 - x1);
  int dy = (y1 > y0) ? (y1 - y0) : (y0 - y1);
  int sx = (x0 < x1) ? 1 : -1;
  int sy = (y0 < y1) ? 1 : -1;
  int err = dx - dy;

  for (;;)
    {
      mr_pixel(x0, y0, c);

      if (x0 == x1 && y0 == y1)
        {
          break;
        }

      {
        int e2 = err * 2;

        if (e2 > -dy)
          {
            err -= dy;
            x0 += sx;
          }

        if (e2 < dx)
          {
            err += dx;
            y0 += sy;
          }
      }
    }
}

void mr_fill_circle(int cx, int cy, int r, uint16_t c)
{
  int dy;

  for (dy = -r; dy <= r; dy++)
    {
      int span = (int)(sqrtf((float)(r * r - dy * dy)) + 0.5f);

      mr_fill(cx - span, cy + dy, span * 2 + 1, 1, c);
    }
}

void mr_circle(int cx, int cy, int r, uint16_t c)
{
  int x = r;
  int y = 0;
  int err = 1 - r;

  while (x >= y)
    {
      mr_pixel(cx + x, cy + y, c);
      mr_pixel(cx + y, cy + x, c);
      mr_pixel(cx - y, cy + x, c);
      mr_pixel(cx - x, cy + y, c);
      mr_pixel(cx - x, cy - y, c);
      mr_pixel(cx - y, cy - x, c);
      mr_pixel(cx + y, cy - x, c);
      mr_pixel(cx + x, cy - y, c);
      y++;

      if (err < 0)
        {
          err += 2 * y + 1;
        }
      else
        {
          x--;
          err += 2 * (y - x) + 1;
        }
    }
}

void mr_shadow(int x, int y, int w, int h, int r, uint8_t alpha)
{
  /* 카드 아래 옅은 그림자 — 위쪽으로 갈수록 사라진다 */

  int i;

  for (i = 0; i < 3; i++)
    {
      uint8_t a = (uint8_t)(alpha * (3 - i) / 3);

      mr_fill_round_a(x + 1, y + 1 + i, w - 2, h, r, 0x0000, a);
    }
}

/* ---- 글자 ---- */

static const mr_glyph_t *glyph_cp(const mr_font_t *f, uint16_t cp)
{
  unsigned i;

  if (cp >= 32 && cp < 127)
    {
      return &f->glyph[cp - 32];
    }

  for (i = 0; i < mr_font_extra_count; i++)
    {
      if (mr_font_extra[i] == cp)
        {
          return &f->glyph[95 + i];
        }
    }

  return NULL;
}

int mr_text_h(const mr_font_t *f)
{
  return f->ascent;
}

static int utf8_next(const char **s, uint16_t *cp)
{
  const unsigned char *p = (const unsigned char *)*s;

  if (*p == 0)
    {
      return 0;
    }

  if (p[0] < 0x80)
    {
      *cp = p[0];
      *s += 1;
    }
  else if ((p[0] & 0xE0) == 0xC0 && p[1])
    {
      *cp = (uint16_t)(((p[0] & 0x1F) << 6) | (p[1] & 0x3F));
      *s += 2;
    }
  else if ((p[0] & 0xF0) == 0xE0 && p[1] && p[2])
    {
      *cp = (uint16_t)(((p[0] & 0x0F) << 12) | ((p[1] & 0x3F) << 6) |
                       (p[2] & 0x3F));
      *s += 3;
    }
  else
    {
      *cp = '?';
      *s += 1;
    }

  return 1;
}

int mr_text_w(const mr_font_t *f, const char *s)
{
  int w = 0;
  uint16_t cp;

  while (utf8_next(&s, &cp))
    {
      const mr_glyph_t *g = glyph_cp(f, cp);

      if (g)
        {
          w += g->adv;
        }
    }

  return w;
}

void mr_text_a(int x, int y, const mr_font_t *f, const char *s, uint16_t c,
               uint8_t alpha)
{
  int pen = x;
  int base = y + f->ascent;
  uint16_t cp;

  while (utf8_next(&s, &cp))
    {
      const mr_glyph_t *g = glyph_cp(f, cp);
      int gx, gyy;

      if (g == NULL)
        {
          continue;
        }

      for (gyy = 0; gyy < g->h; gyy++)
        {
          int py = base + g->by + gyy;

          if (py < g_cy0 || py >= g_cy1)
            {
              continue;
            }

          for (gx = 0; gx < g->w; gx++)
            {
              int px = pen + g->bx + gx;
              unsigned idx = g->off + gyy * ((g->w + 1) / 2) + (gx >> 1);
              uint8_t byte = f->bits[idx];
              uint8_t a = (uint8_t)((gx & 1) ? (byte >> 4) : (byte & 0x0F));

              if (px < g_cx0 || px >= g_cx1 || a == 0)
                {
                  continue;
                }

              a = (uint8_t)(a * 17);      /* 0..15 -> 0..255 */

              if (alpha != 255)
                {
                  a = (uint8_t)((a * alpha) / 255);
                }

              g_fb[py * MR_W + px] = mr_blend(g_fb[py * MR_W + px], c, a);
            }
        }

      pen += g->adv;
    }

  mr_gfx_dirty(x, y, pen - x + 2, f->ascent + 8);
}

void mr_text(int x, int y, const mr_font_t *f, const char *s, uint16_t c)
{
  mr_text_a(x, y, f, s, c, 255);
}

void mr_text_c(int cx, int y, const mr_font_t *f, const char *s, uint16_t c)
{
  mr_text(cx - mr_text_w(f, s) / 2, y, f, s, c);
}

void mr_text_r(int rx, int y, const mr_font_t *f, const char *s, uint16_t c)
{
  mr_text(rx - mr_text_w(f, s), y, f, s, c);
}

void mr_text_rc(int rx, int y, const mr_font_t *f, const char *s, uint16_t c)
{
  int w = mr_text_w(f, s);

  mr_text(rx - w / 2, y, f, s, c);
}

/* ---- 아이콘 ---- */

void mr_icon_battery(int x, int y, int w, int h, int percent, uint16_t c)
{
  int iw = w - 3;
  int fill;

  mr_stroke_round(x, y, iw, h, 3, c);
  mr_fill_round(x + iw + 1, y + h / 4, 2, h / 2, 1, c);

  if (percent < 0) percent = 0;
  if (percent > 100) percent = 100;

  fill = (iw - 4) * percent / 100;

  if (fill > 0)
    {
      mr_fill_round(x + 2, y + 2, fill, h - 4, 1, c);
    }
}

void mr_icon_signal(int x, int y, int h, int level, uint16_t c)
{
  int i;

  for (i = 0; i < 4; i++)
    {
      int bh = (h * (i + 1)) / 4;

      if (i < level)
        {
          mr_fill_round(x + i * 3, y + h - bh, 2, bh, 1, c);
        }
      else
        {
          mr_fill_a(x + i * 3, y + h - bh, 2, bh, c, 60);
        }
    }
}

void mr_icon_speaker(int x, int y, int muted, uint16_t c)
{
  mr_fill(x, y + 2, 2, 4, c);
  mr_fill(x + 2, y, 2, 8, c);

  if (muted)
    {
      mr_line(x + 6, y + 2, x + 9, y + 6, c);
      mr_line(x + 9, y + 2, x + 6, y + 6, c);
    }
  else
    {
      mr_pixel(x + 6, y + 1, c);
      mr_pixel(x + 7, y + 2, c);
      mr_pixel(x + 7, y + 5, c);
      mr_pixel(x + 6, y + 6, c);
      mr_pixel(x + 9, y, c);
      mr_pixel(x + 10, y + 2, c);
      mr_pixel(x + 10, y + 5, c);
      mr_pixel(x + 9, y + 7, c);
    }
}

void mr_icon_chevron_r(int x, int y, uint16_t c)
{
  mr_line(x, y, x + 3, y + 3, c);
  mr_line(x + 3, y + 3, x, y + 6, c);
  mr_line(x + 1, y, x + 4, y + 3, c);
  mr_line(x + 4, y + 3, x + 1, y + 6, c);
}

void mr_icon_chevron_l(int x, int y, uint16_t c)
{
  mr_line(x + 3, y, x, y + 3, c);
  mr_line(x, y + 3, x + 3, y + 6, c);
  mr_line(x + 4, y, x + 1, y + 3, c);
  mr_line(x + 1, y + 3, x + 4, y + 6, c);
}

void mr_icon_chevron_d(int x, int y, uint16_t c)
{
  mr_line(x, y, x + 3, y + 3, c);
  mr_line(x + 3, y + 3, x + 6, y, c);
}

void mr_icon_dot(int cx, int cy, int r, uint16_t c)
{
  mr_fill_circle(cx, cy, r, c);
}

void mr_icon_check(int x, int y, uint16_t c)
{
  mr_line(x, y + 4, x + 2, y + 6, c);
  mr_line(x + 2, y + 6, x + 6, y, c);
  mr_line(x + 1, y + 4, x + 2, y + 5, c);
  mr_line(x + 2, y + 5, x + 7, y - 1, c);
}

void mr_icon_antenna(int x, int y, int level, uint16_t c)
{
  /* 안테나 + 신호 아크: level 0..3 */
  mr_fill(x + 3, y + 4, 1, 4, c);
  mr_fill(x + 2, y + 8, 3, 1, c);
  mr_fill(x + 3, y + 3, 1, 1, c);

  if (level >= 1)
    {
      mr_pixel(x + 1, y + 2, c);
      mr_pixel(x + 1, y + 1, c);
      mr_pixel(x + 2, y + 1, c);
      mr_pixel(x, y + 1, c);
    }

  if (level >= 2)
    {
      mr_pixel(x + 5, y + 2, c);
      mr_pixel(x + 5, y + 1, c);
      mr_pixel(x + 6, y + 1, c);
      mr_pixel(x + 4, y + 1, c);
      mr_pixel(x + 6, y, c);
      mr_pixel(x, y, c);
    }

  if (level >= 3)
    {
      mr_pixel(x + 7, y, c);
      mr_pixel(x + 8, y, c);
      mr_pixel(x - 2, y, c);
      mr_pixel(x - 1, y, c);
    }
}

void mr_gfx_clip(int x, int y, int w, int h)
{
  if (w <= 0 || h <= 0)
    {
      g_cx0 = 0;
      g_cy0 = 0;
      g_cx1 = 0;
      g_cy1 = 0;
      return;
    }

  g_cx0 = (int16_t)(x < 0 ? 0 : x);
  g_cy0 = (int16_t)(y < 0 ? 0 : y);
  g_cx1 = (int16_t)(x + w > MR_W ? MR_W : x + w);
  g_cy1 = (int16_t)(y + h > MR_H ? MR_H : y + h);
}

void mr_gfx_clip_off(void)
{
  g_cx0 = 0;
  g_cy0 = 0;
  g_cx1 = MR_W;
  g_cy1 = MR_H;
}
