/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 *
 * 16-bit mono WAV helpers for the host decoder tests.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

int wav_write(const char *path, const int16_t *samples, size_t n, int fs);
int16_t *wav_read(const char *path, size_t *n, int *fs);
void add_noise(int16_t *s, size_t n, float amp, uint32_t seed);
void add_offset(int16_t *s, size_t n, int off);
