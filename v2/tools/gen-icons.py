#!/usr/bin/env python3
"""Generate the 24x24 dot-art menu icons used by the 5x2 grid.

Each icon is rasterised here once and emitted as 24 strings of 24 characters
('#' = ink). The firmware draws them pixel by pixel, so they stay crisp on the
1.9" panel and never depend on arc/line rounding at runtime.

    python3 tools/gen-icons.py > /tmp/icons.txt
"""
import importlib.util
import math
import os

_spec = importlib.util.spec_from_file_location(
    'gen_bt_icon', os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                'gen-bt-icon.py'))
_bt = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(_bt)

N = 24


def blank():
    return [['.'] * N for _ in range(N)]


def put(g, x, y):
    if 0 <= x < N and 0 <= y < N:
        g[int(round(y))][int(round(x))] = '#'


def line(g, x0, y0, x1, y1):
    n = int(max(abs(x1 - x0), abs(y1 - y0)) * 2) + 1
    for i in range(n + 1):
        t = i / n
        put(g, x0 + (x1 - x0) * t, y0 + (y1 - y0) * t)


def rect(g, x0, y0, x1, y1, fill=False, w=1.0):
    if fill:
        for y in range(int(y0), int(y1) + 1):
            for x in range(int(x0), int(x1) + 1):
                put(g, x, y)
    else:
        for k in range(int(w)):
            line(g, x0, y0 + k, x1, y0 + k)
            line(g, x0, y1 - k, x1, y1 - k)
            line(g, x0 + k, y0, x0 + k, y1)
            line(g, x1 - k, y0, x1 - k, y1)


def circle(g, cx, cy, r, fill=False, w=1.0):
    if fill:
        for y in range(N):
            for x in range(N):
                if (x - cx) ** 2 + (y - cy) ** 2 <= r * r:
                    put(g, x, y)
        return
    for k in range(int(w)):
        rr = r - k
        steps = int(rr * 8) + 8
        for i in range(steps):
            a = 2 * math.pi * i / steps
            put(g, cx + rr * math.cos(a), cy + rr * math.sin(a))


def arc(g, cx, cy, r, a0, a1, w=1.0):
    for k in range(int(w)):
        rr = r - k
        steps = int(rr * 6) + 6
        for i in range(steps + 1):
            a = math.radians(a0 + (a1 - a0) * i / steps)
            put(g, cx + rr * math.cos(a), cy + rr * math.sin(a))


def star(g, cx, cy, r_out, r_in):
    pts = []
    for i in range(10):
        a = -math.pi / 2 + i * math.pi / 5
        r = r_out if i % 2 == 0 else r_in
        pts.append((cx + r * math.cos(a), cy + r * math.sin(a)))
    for i in range(10):
        x0, y0 = pts[i]
        x1, y1 = pts[(i + 1) % 10]
        line(g, x0, y0, x1, y1)


def poly(g, pts, fill=False):
    if fill:
        ys = [p[1] for p in pts]
        for y in range(int(min(ys)), int(max(ys)) + 1):
            xs = []
            for i in range(len(pts)):
                x0, y0 = pts[i]
                x1, y1 = pts[(i + 1) % len(pts)]
                if (y0 <= y < y1) or (y1 <= y < y0):
                    xs.append(x0 + (y - y0) * (x1 - x0) / (y1 - y0))
            xs.sort()
            for i in range(0, len(xs) - 1, 2):
                for x in range(int(xs[i]), int(xs[i + 1]) + 1):
                    put(g, x, y)
        return
    for i in range(len(pts)):
        x0, y0 = pts[i]
        x1, y1 = pts[(i + 1) % len(pts)]
        line(g, x0, y0, x1, y1)


def icon_radio():
    g = blank()
    rect(g, 3, 8, 20, 21, w=2)           # body
    line(g, 16, 8, 20, 2)                # antenna
    circle(g, 19, 2, 1.6, fill=True)
    rect(g, 6, 11, 11, 18, w=1)          # speaker
    for y in (12, 14, 16):
        line(g, 6.5, y, 10.5, y)
    circle(g, 16, 14, 3, w=2)            # dial
    line(g, 16, 14, 18, 12)
    rect(g, 6, 20, 11, 20, w=1)
    return g


def icon_tune():
    g = blank()
    line(g, 3, 18, 20, 18)               # tuning rail
    line(g, 3, 19, 20, 19)
    for x in range(4, 21, 4):            # ticks
        line(g, x, 14, x, 17)
    circle(g, 9, 13, 3, fill=True)       # knob
    line(g, 9, 8, 9, 10)
    return g


def icon_audio():
    g = blank()
    poly(g, [(4, 9), (8, 9), (13, 4), (13, 20), (8, 15), (4, 15)], fill=True)
    arc(g, 15, 12, 4, -55, 55, w=1)
    arc(g, 15, 12, 7, -55, 55, w=1)
    return g


def icon_display():
    g = blank()
    circle(g, 12, 12, 5, fill=True)
    for i in range(8):                   # 8 rays
        a = math.radians(i * 45)
        line(g, 12 + 7 * math.cos(a), 12 + 7 * math.sin(a),
             12 + 10 * math.cos(a), 12 + 10 * math.sin(a))
    return g


def icon_network():
    g = blank()
    circle(g, 12, 19, 2, fill=True)      # dot at the bottom
    for r in (6, 10, 14):                # upright fan
        arc(g, 12, 19, r, -55, -125, w=1)
    return g


def icon_bt():
    # The Bluetooth rune is one filled outline; tools/gen-bt-icon.py owns it so
    # the 24x24 tile and the 9x11 status rune stay the same shape.
    g = blank()
    for y, row in enumerate(_bt.menu()):
        for x, ch in enumerate(row):
            if ch == '#':
                g[y][x] = '#'
    return g


def icon_presets():
    g = blank()
    pts = []
    for i in range(10):
        a = -math.pi / 2 + i * math.pi / 5
        r = 10 if i % 2 == 0 else 4.4
        pts.append((12 + r * math.cos(a), 12 + r * math.sin(a)))
    poly(g, pts, fill=True)
    return g


def icon_tools():
    g = blank()
    # diagonal wrench: handle + open jaw
    line(g, 5, 19, 14, 10)
    line(g, 7, 21, 16, 12)
    line(g, 5, 19, 7, 21)
    circle(g, 17, 7, 4, w=2)
    line(g, 15, 9, 19, 5)
    circle(g, 13, 11, 2, fill=True)
    return g


def icon_system():
    g = blank()
    circle(g, 12, 12, 6, w=2)            # ring
    for i in range(8):                   # blocky teeth
        a = math.radians(i * 45)
        cx = 12 + 8 * math.cos(a)
        cy = 12 + 8 * math.sin(a)
        for dx in (-2, -1, 0, 1, 2):
            for dy in (-2, -1, 0, 1, 2):
                put(g, cx + dx, cy + dy)
    circle(g, 12, 12, 2, fill=True)
    return g


def icon_decode():
    g = blank()
    for x in range(2, 22):
        y = 11 - 5 * math.sin((x - 2) / 20 * 4 * math.pi)
        for k in (-1, 0, 1):
            put(g, x, y + k)
    line(g, 2, 20, 21, 20)
    return g


def icon_clock():
    g = blank()
    circle(g, 12, 12, 9, w=2)
    line(g, 12, 12, 12, 6)
    line(g, 12, 12, 16, 14)
    circle(g, 12, 12, 1.6, fill=True)
    return g


def icon_weather():
    g = blank()
    circle(g, 15, 8, 4, fill=True)       # sun
    for i in range(8):
        a = math.radians(i * 45)
        line(g, 15 + 5.5 * math.cos(a), 8 + 5.5 * math.sin(a),
             15 + 7.5 * math.cos(a), 8 + 7.5 * math.sin(a))
    circle(g, 8, 15, 4, fill=True)       # cloud
    circle(g, 13, 14, 5, fill=True)
    rect(g, 4, 15, 19, 19, fill=True)
    return g


def icon_files():
    g = blank()
    rect(g, 3, 7, 21, 20, w=2)
    rect(g, 3, 4, 11, 7, w=2)            # tab
    line(g, 4, 7, 11, 7)
    return g


def icon_addons():
    g = blank()
    poly(g, [(4, 8), (9, 8), (9, 4), (15, 4), (15, 8), (20, 8),
             (20, 20), (4, 20)], fill=False)
    circle(g, 12, 8, 3, fill=True)       # top knob
    circle(g, 20, 14, 3, fill=True)      # side knob
    return g


def icon_language():
    g = blank()
    circle(g, 12, 12, 9, w=2)
    line(g, 3, 12, 21, 12)
    for r in (4, 7):
        meridian(g, 12, 12, r)
    return g


def meridian(g, cx, cy, rx):
    # vertical meridians of a globe
    for i in range(80):
        a = 2 * math.pi * i / 80
        put(g, cx + rx * math.cos(a), cy + 11 * math.sin(a))


ICONS = {
    'radio': icon_radio(), 'tune': icon_tune(), 'audio': icon_audio(),
    'display': icon_display(), 'network': icon_network(), 'bt': icon_bt(),
    'presets': icon_presets(), 'tools': icon_tools(), 'system': icon_system(),
    'decode': icon_decode(), 'clock': icon_clock(), 'weather': icon_weather(),
    'files': icon_files(), 'addons': icon_addons(), 'language': icon_language(),
}

ORDER = ['radio', 'tune', 'audio', 'display', 'network', 'bt', 'presets',
         'tools', 'system', 'decode', 'clock', 'weather', 'power', 'list',
         'files', 'addons', 'language']
BLANK = ['.' * N] * N


def emit_header(path):
    rows = []
    rows.append('/*')
    rows.append(' * SPDX-License-Identifier: MIT')
    rows.append(' * Copyright (c) miniradio Contributors')
    rows.append(' * Copyright (c) 2026 GNBD')
    rows.append(' *')
    rows.append(' * 24x24 dot-art menu icons (generated by tools/gen-icons.py).')
    rows.append(' * One string per row, "#" = ink.')
    rows.append(' */')
    rows.append('#pragma once')
    rows.append('')
    rows.append('static const char *const UI_ICON[%d][%d] = {' % (len(ORDER), N))
    for name in ORDER:
        art = ICONS.get(name, BLANK)
        rows.append('    {   /* %s */' % name)
        for row in art:
            rows.append('        "' + ''.join(row) + '",')
        rows.append('    },')
    rows.append('};')
    with open(path, 'w') as f:
        f.write('\n'.join(rows) + '\n')
    print('wrote', path)


if __name__ == '__main__':
    import sys
    if len(sys.argv) > 1:
        emit_header(sys.argv[1])
    else:
        for name, g in ICONS.items():
            print(f'/* {name} */')
            print('    ' + '",\n    "'.join(''.join(row) for row in g) + '",')
