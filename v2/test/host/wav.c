/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GNBD
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wav.h"

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static void put16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

int wav_write(const char *path, const int16_t *samples, size_t n, int fs)
{
    FILE *f = fopen(path, "wb");
    if (!f) {
        return -1;
    }
    uint8_t hdr[44];
    uint32_t data = (uint32_t)(n * 2);
    memcpy(hdr, "RIFF", 4);
    put32(hdr + 4, 36 + data);
    memcpy(hdr + 8, "WAVEfmt ", 8);
    put32(hdr + 16, 16);
    put16(hdr + 20, 1);
    put16(hdr + 22, 1);
    put32(hdr + 24, (uint32_t)fs);
    put32(hdr + 28, (uint32_t)fs * 2);
    put16(hdr + 32, 2);
    put16(hdr + 34, 16);
    memcpy(hdr + 36, "data", 4);
    put32(hdr + 40, data);
    fwrite(hdr, 1, sizeof(hdr), f);
    fwrite(samples, 2, n, f);
    fclose(f);
    return 0;
}

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

int16_t *wav_read(const char *path, size_t *n, int *fs)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 44) {
        fclose(f);
        return NULL;
    }
    uint8_t *buf = (uint8_t *)malloc((size_t)sz);
    if (!buf) {
        fclose(f);
        return NULL;
    }
    if (fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
        free(buf);
        fclose(f);
        return NULL;
    }
    fclose(f);
    if (memcmp(buf, "RIFF", 4) != 0 || memcmp(buf + 8, "WAVE", 4) != 0) {
        free(buf);
        return NULL;
    }
    size_t pos = 12;
    int rate = 8000;
    const uint8_t *data = NULL;
    uint32_t dlen = 0;
    while (pos + 8 <= (size_t)sz) {
        uint32_t len = rd32(buf + pos + 4);
        if (memcmp(buf + pos, "fmt ", 4) == 0 && pos + 8 + 16 <= (size_t)sz) {
            rate = (int)rd32(buf + pos + 12);
        } else if (memcmp(buf + pos, "data", 4) == 0) {
            data = buf + pos + 8;
            dlen = len;
            break;
        }
        pos += 8 + len + (len & 1);
    }
    if (!data) {
        free(buf);
        return NULL;
    }
    size_t count = dlen / 2;
    int16_t *out = (int16_t *)malloc(count * 2 + 2);
    if (!out) {
        free(buf);
        return NULL;
    }
    memcpy(out, data, count * 2);
    free(buf);
    *n = count;
    *fs = rate;
    return out;
}

void add_noise(int16_t *s, size_t n, float amp, uint32_t seed)
{
    uint32_t st = seed ? seed : 1;
    for (size_t i = 0; i < n; ++i) {
        st = st * 1664525u + 1013904223u;
        float r = ((float)((st >> 8) & 0xFFFF) / 32768.0f) - 1.0f;
        float v = (float)s[i] + r * amp;
        if (v > 32767.0f) { v = 32767.0f; }
        if (v < -32768.0f) { v = -32768.0f; }
        s[i] = (int16_t)v;
    }
}

void add_offset(int16_t *s, size_t n, int off)
{
    for (size_t i = 0; i < n; ++i) {
        s[i] = (int16_t)(s[i] + off);
    }
}
