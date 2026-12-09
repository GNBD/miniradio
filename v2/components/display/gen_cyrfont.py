#!/usr/bin/env python3
"""Build a 16x16 Cyrillic bitmap table for the display component."""
from PIL import Image, ImageDraw, ImageFont

FONT = "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"
FALLBACKS = ["/usr/share/fonts/truetype/freefont/FreeSans.ttf"]

CHARS = ["\u0401"] + [chr(c) for c in range(0x0410, 0x0430)] + \
        [chr(c) for c in range(0x0430, 0x0450)] + ["\u0451"]
assert len(CHARS) == 66, len(CHARS)

try:
    font = ImageFont.truetype(FONT, 15)
except OSError:
    font = ImageFont.truetype(FALLBACKS[0], 15)

rows = []
for ch in CHARS:
    img = Image.new("L", (24, 24), 0)
    d = ImageDraw.Draw(img)
    d.text((4, 2), ch, fill=255, font=font)
    # crop to 16x16 around the glyph
    bbox = img.getbbox()
    out = Image.new("L", (16, 16), 0)
    if bbox:
        glyph = img.crop(bbox)
        w, h = glyph.size
        if w > 16:
            glyph = glyph.resize((16, max(1, int(h * 16 / w))))
            w, h = glyph.size
        if h > 16:
            glyph = glyph.resize((max(1, int(w * 16 / h)), 16))
            w, h = glyph.size
        out.paste(glyph, ((16 - w) // 2, (16 - h) // 2))
    px = out.load()
    bits = []
    for y in range(16):
        v = 0
        for x in range(16):
            if px[x, y] > 110:
                v |= 1 << (15 - x)
        bits.append(v)
    rows.append(bits)

with open("cyrfont.c", "w") as f:
    f.write("""/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * Cyrillic bitmap font (16x16, one glyph per 32 bytes).
 * Covers U+0401, U+0410..U+044F and U+0451 so Russian language packs draw
 * with real letters instead of an empty box.
 */
#include "krfont.h"

#define CYR_COUNT 66

static const uint8_t s_cyr[CYR_COUNT][32] = {
""")
    for ch, bits in zip(CHARS, rows):
        f.write("    { /* %s U+%04X */\n" % (ch, ord(ch)))
        for i in range(0, 16, 4):
            f.write("      0x%02X, 0x%02X, 0x%02X, 0x%02X, 0x%02X, 0x%02X, 0x%02X, 0x%02X,\n"
                    % ((bits[i] >> 8) & 0xFF, bits[i] & 0xFF,
                       (bits[i + 1] >> 8) & 0xFF, bits[i + 1] & 0xFF,
                       (bits[i + 2] >> 8) & 0xFF, bits[i + 2] & 0xFF,
                       (bits[i + 3] >> 8) & 0xFF, bits[i + 3] & 0xFF))
        f.write("    },\n")
    f.write("""};

const uint8_t *cyrfont16_glyph(uint32_t cp)
{
    switch (cp) {
    case 0x0401: return s_cyr[0];
    case 0x0451: return s_cyr[65];
    default: break;
    }
    if (cp >= 0x0410 && cp <= 0x044F) {
        return s_cyr[1 + (cp - 0x0410)];
    }
    return 0;
}
""")
print("wrote cyrfont.c", len(rows), "glyphs")
