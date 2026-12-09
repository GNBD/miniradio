/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * JS8 receive chain: FT8-style 8-FSK/GFSK modem with the JS8Call frame
 * (LDPC(174,87), CRC-12, 3-bit transmission header).
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "dsp.h"

#ifdef __cplusplus
extern "C" {
#endif

struct ftx_waterfall_tag;

/* Decode a full 15 s slot from an already built waterfall.  The waterfall
   type is shared with the FT8 path (see mode_ft8.h). */
int js8_decode(const void *wf, dsp_result_t *out, int max);

#ifdef DSP_ENABLE_ENCODE
int js8_selftest(void);
size_t js8_encode_heartbeat(const char *call, const char *grid, bool cq,
                            int16_t *out, size_t cap, int fs, float f0, float amp);
size_t js8_encode_directed(const char *from, const char *to, int cmd, int num,
                           int16_t *out, size_t cap, int fs, float f0, float amp);
size_t js8_encode_data(const char *text, int16_t *out, size_t cap, int fs,
                       float f0, float amp);
#endif

#ifdef __cplusplus
}
#endif
