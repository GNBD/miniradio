/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * 16x16 Hangul bitmap font (pre-composed syllables, U+AC00..U+D7A3).
 * The bitmap data is generated from NanumGothic Regular (OFL 1.1) by
 * tools/gen-krfont.py and embedded as fonts/kr16.bin.
 */
#pragma once

#include <stdint.h>

#define KRFONT_W 16
#define KRFONT_H 16
#define KRFONT_BYTES 32

#ifdef __cplusplus
extern "C" {
#endif

/* Returns a 32-byte, row-major, MSB-first cell, or NULL when the code point
   has no bitmap (everything outside the Hangul syllable block). */
const uint8_t *krfont16_glyph(uint32_t cp);

/* Cyrillic cell (U+0401, U+0410..U+044F, U+0451), or NULL. */
const uint8_t *cyrfont16_glyph(uint32_t cp);

/* Decodes one UTF-8 sequence. Returns the code point and stores how many bytes
   it used (1 on a malformed lead byte). */
uint32_t krfont_utf8_next(const char *s, int *len);

#ifdef __cplusplus
}
#endif
