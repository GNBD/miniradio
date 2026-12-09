#!/usr/bin/env python3
"""Generate the 24x16 pixel-art flags used by the Language screen.

Each flag is one 24x16 dot matrix where a single character is one palette
index. The firmware maps the character to an RGB565 colour and plots the pixel
1:1, so the flags stay sharp and never depend on shape rounding at runtime.

    python3 tools/gen-flags.py > main/ui/ui_flags.h
"""
import math

W, H = 24, 16

# palette index -> meaning (the RGB565 values live in ui_flags.h)
#   .  none (background shows through)
#   w  white      k  black       r  red
#   n  navy       b  blue        g  green      y  yellow
WHITE, BLACK, RED = 'w', 'k', 'r'
NAVY, BLUE, GREEN, YELLOW = 'n', 'b', 'g', 'y'
NONE = '.'


def blank(ch):
    return [[ch] * W for _ in range(H)]


def hbands(bands):
    """[(height_in_rows, colour), ...] top to bottom; heights are relative."""
    g = blank(NONE)
    total = sum(h for h, _ in bands)
    y = 0
    for i, (h, c) in enumerate(bands):
        end = H if i == len(bands) - 1 else y + round(h * H / total)
        for yy in range(y, end):
            for xx in range(W):
                g[yy][xx] = c
        y = end
    return g


def vbands(bands):
    g = blank(NONE)
    total = sum(w for w, _ in bands)
    x = 0
    for i, (w, c) in enumerate(bands):
        end = W if i == len(bands) - 1 else x + round(w * W / total)
        for yy in range(H):
            for xx in range(x, end):
                g[yy][xx] = c
        x = end
    return g


def disc(g, cx, cy, r, c):
    for y in range(H):
        for x in range(W):
            if (x + 0.5 - cx) ** 2 + (y + 0.5 - cy) ** 2 <= r * r:
                g[y][x] = c


# --- KR: white field, taegeuk disc, four trigrams -------------------------
def flag_kr():
    g = blank(WHITE)
    cx, cy, r = 11.5, 7.5, 4.5
    for y in range(H):
        for x in range(W):
            dx = x + 0.5 - cx
            dy = y + 0.5 - cy
            if dx * dx + dy * dy > r * r:
                continue
            # red top half with the lobe dipping down left of centre,
            # blue bottom half with the lobe rising right of centre
            left = (dx + r / 2) ** 2 + dy * dy <= (r / 2) ** 2
            right = (dx - r / 2) ** 2 + dy * dy <= (r / 2) ** 2
            if left:
                g[y][x] = RED
            elif right:
                g[y][x] = BLUE
            else:
                g[y][x] = RED if dy < 0 else BLUE

    def trigram(x0, y0, solid):
        for i, s in enumerate(solid):
            yy = y0 + i * 2
            if s:
                for k in range(5):
                    g[yy][x0 + k] = BLACK
            else:
                for k in (0, 1, 3, 4):
                    g[yy][x0 + k] = BLACK

    trigram(0, 0, (True, True, True))       # ☰ geon, top left
    trigram(0, 10, (False, False, False))   # ☷ gon, bottom left
    trigram(19, 0, (False, True, False))    # ☵ gam, top right
    trigram(19, 10, (True, False, True))    # ☲ ri, bottom right
    return g


# --- GB: union jack ------------------------------------------------------
def flag_gb():
    g = blank(NAVY)
    slope = H / W
    for y in range(H):
        for x in range(W):
            px, py = x + 0.5, y + 0.5
            d1 = py - slope * px
            d2 = (H - py) - slope * px
            if abs(d1) <= 1.15 or abs(d2) <= 1.15:
                g[y][x] = WHITE
    for y in range(H):
        for x in range(W):
            px, py = x + 0.5, y + 0.5
            d1 = py - slope * px
            d2 = (H - py) - slope * px
            if abs(d1) <= 0.5 or abs(d2) <= 0.5:
                g[y][x] = RED
    for y in range(H):
        for x in range(W):
            if 10 <= x <= 13:
                g[y][x] = WHITE
            if 6 <= y <= 9:
                g[y][x] = WHITE
    for y in range(H):
        for x in range(W):
            if 11 <= x <= 12:
                g[y][x] = RED
            if 7 <= y <= 8:
                g[y][x] = RED
    return g


# --- US: thirteen stripes + canton --------------------------------------
def flag_us():
    g = blank(WHITE)
    for y in range(H):
        stripe = y * 13 // H
        for x in range(W):
            g[y][x] = RED if stripe % 2 == 0 else WHITE
    for y in range(9):
        for x in range(12):
            g[y][x] = NAVY
    for (sx, sy) in ((2, 1), (5, 1), (8, 1), (3, 4), (6, 4), (9, 4),
                     (2, 7), (5, 7), (8, 7)):
        g[sy][sx] = WHITE
    return g


def flag_jp():
    g = blank(WHITE)
    disc(g, 12.0, 8.0, 4.3, RED)
    return g


def flag_cn():
    g = blank(RED)
    star = [(3, 2), (2, 3), (3, 3), (4, 3), (3, 4)]
    for y, x in star:
        g[y][x] = YELLOW
    for y, x in ((1, 8), (4, 10), (7, 9), (9, 6)):
        g[y][x] = YELLOW
    return g


def flag_de():
    return hbands([(1, BLACK), (1, RED), (1, YELLOW)])


def flag_fr():
    return vbands([(1, BLUE), (1, WHITE), (1, RED)])


def flag_it():
    return vbands([(1, GREEN), (1, WHITE), (1, RED)])


def flag_es():
    return hbands([(1, RED), (2, YELLOW), (1, RED)])


def flag_ru():
    return hbands([(1, WHITE), (1, BLUE), (1, RED)])


FLAGS = [
    ('KR', flag_kr),
    ('GB', flag_gb),
    ('US', flag_us),
    ('JP', flag_jp),
    ('CN', flag_cn),
    ('DE', flag_de),
    ('FR', flag_fr),
    ('IT', flag_it),
    ('ES', flag_es),
    ('RU', flag_ru),
]

HEADER = '''/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * 24x16 pixel-art flags for the Language screen (generated by
 * tools/gen-flags.py). One character per pixel; the renderer maps the
 * character to an RGB565 colour and plots it 1:1.
 */
#pragma once

#include <stdint.h>

#define UI_FLAG_W 24
#define UI_FLAG_H 16

/* '.' = no pixel (background), 'w' white, 'k' black, 'r' red,
   'n' navy, 'b' blue, 'g' green, 'y' yellow */
static const uint16_t UI_FLAG_PAL[128] = {
    ['w'] = 0xFFFF,
    ['k'] = 0x0000,
    ['r'] = 0xF800,
    ['n'] = 0x010D,
    ['b'] = 0x0296,
    ['g'] = 0x0400,
    ['y'] = 0xFE60,
};
'''


def main():
    out = [HEADER]
    for code, fn in FLAGS:
        out.append('static const char *const UI_FLAG_%s[UI_FLAG_H] = {' % code)
        for row in fn():
            out.append('    "%s",' % ''.join(row))
        out.append('};')
        out.append('')
    out.append('typedef struct {')
    out.append('    const char *code;')
    out.append('    const char *const *rows;')
    out.append('} ui_flag_t;')
    out.append('')
    out.append('static const ui_flag_t UI_FLAGS[] = {')
    for code, _ in FLAGS:
        out.append('    { "%s", UI_FLAG_%s },' % (code, code))
    out.append('};')
    out.append('#define UI_FLAG_COUNT '
               '((int)(sizeof(UI_FLAGS) / sizeof(UI_FLAGS[0])))')
    print('\n'.join(out))
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
