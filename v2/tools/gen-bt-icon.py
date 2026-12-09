#!/usr/bin/env python3
"""Rasterise the Bluetooth rune from one polygon (even-odd fill).

The 24x24 menu icon and the 9x11 status-bar rune come from the same outline,
so both keep the Material shape. Every pixel is decided by the even-odd rule
at pixel centres; nothing is scaled or interpolated at runtime.

    python3 tools/gen-bt-icon.py            # both rasters
    python3 tools/gen-bt-icon.py menu       # 24x24 only
    python3 tools/gen-bt-icon.py rune       # 9x11 only
"""

POLY = [
    (17.71, 7.71), (12, 2), (11, 2), (11, 9.59), (6.41, 5), (5, 6.41),
    (10.59, 12), (5, 17.59), (6.41, 19), (11, 14.41), (11, 22), (12, 22),
    (17.71, 16.29), (13.41, 12),
]

# outline bounding box (x 5..17.71, y 2..22)
BOX_X0, BOX_Y0, BOX_X1, BOX_Y1 = 5.0, 2.0, 17.71, 22.0


def raster(w, h, scale, ox, oy):
    pts = [(x * scale + ox, y * scale + oy) for x, y in POLY]
    grid = [['.'] * w for _ in range(h)]
    n = len(pts)
    for py in range(h):
        yc = py + 0.5
        xs = []
        for i in range(n):
            x0, y0 = pts[i]
            x1, y1 = pts[(i + 1) % n]
            if (y0 <= yc < y1) or (y1 <= yc < y0):
                xs.append(x0 + (yc - y0) * (x1 - x0) / (y1 - y0))
        xs.sort()
        for k in range(0, len(xs) - 1, 2):
            for px in range(w):
                xc = px + 0.5
                if xs[k] <= xc < xs[k + 1]:
                    grid[py][px] = '#'
    return [''.join(row) for row in grid]


def menu():
    """24x24 tile icon, drawn 1:1 from the outline."""
    return raster(24, 24, 1.0, 0.0, 0.0)


def rune():
    """9x11 status-bar rune: the outline refitted to the cell, pixel snapped."""
    w, h = 9, 11
    scale = 0.55
    ox = (w - (BOX_X1 - BOX_X0) * scale) / 2 - BOX_X0 * scale
    oy = -BOX_Y0 * scale
    return raster(w, h, scale, ox, oy)


def main(argv):
    which = argv[1] if len(argv) > 1 else 'both'
    if which in ('menu', 'both'):
        for row in menu():
            print('        "%s",' % row)
    if which == 'both':
        print()
    if which in ('rune', 'both'):
        for row in rune():
            print('    "%s",' % row)
    return 0


if __name__ == '__main__':
    import sys
    raise SystemExit(main(sys.argv))
