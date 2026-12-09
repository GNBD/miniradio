#!/usr/bin/env python3
"""Build the 16x16 Hangul bitmap font used by the display component.

Every pre-composed Hangul syllable (U+AC00..U+D7A3, 11172 glyphs) is rendered
once from NanumGothic Regular (SIL Open Font License 1.1) into a 1bpp cell.
The result is a flat binary: 32 bytes per glyph, row major, MSB first.

    python3 tools/gen-krfont.py <NanumGothic-Regular.ttf> \
        components/display/fonts/kr16.bin
"""
import sys
from PIL import Image, ImageDraw, ImageFont

FIRST, COUNT = 0xAC00, 11172
CELL, PX, OY, THRESHOLD = 16, 14, 0, 100


def main() -> int:
    if len(sys.argv) != 3:
        print(__doc__)
        return 2
    font = ImageFont.truetype(sys.argv[1], PX)
    out = bytearray()
    for i in range(COUNT):
        img = Image.new("L", (CELL, CELL), 0)
        ImageDraw.Draw(img).text((0, OY), chr(FIRST + i), fill=255, font=font)
        for y in range(CELL):
            bits = 0
            for x in range(CELL):
                if img.getpixel((x, y)) >= THRESHOLD:
                    bits |= 1 << (15 - x)
            out += bits.to_bytes(2, "big")
    with open(sys.argv[2], "wb") as f:
        f.write(out)
    print(f"{sys.argv[2]}: {len(out)} bytes ({COUNT} glyphs)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
