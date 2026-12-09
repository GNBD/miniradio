/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * JS8 receive chain.
 *
 * The modem is FT8's: 79 channel symbols, 6.25 baud, 8-FSK, three Costas
 * groups of seven.  JS8 wraps a different frame around it: 87 information
 * bits (72 message + 3 flags + 12 CRC), an LDPC(174,87) code, and its own
 * Costas row.  Frame text follows JS8Call: heartbeat/CQ, directed commands
 * and Huffman-coded free text.
 *
 * Costas row and frame grammar follow the JS8Call protocol description
 * (see licenses/js8core.txt for the ported tables).
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mode_js8.h"
#include "mode_ft8.h"
#include "ft8lib/decode.h"

#define JS8_NN      79
#define JS8_ND      58
#define JS8_NS      21
#define JS8_INFO    87
#define JS8_CODE    174
#define JS8_SYMS    79

/* ------------------------------------------------------------------ tables */

#include "js8_tables_block.h"

/* -------------------------------------------------------------------- CRC */

static uint16_t js8_crc12(const uint8_t *bytes, int n)
{
    uint16_t r = 0;
    for (int i = 0; i < n; ++i) {
        for (int b = 7; b >= 0; --b) {
            int fb = (r & 0x0800) != 0;
            r = (uint16_t)(((r << 1) | ((bytes[i] >> b) & 1)) & 0x0FFF);
            if (fb) {
                r ^= 0x0C06;
            }
        }
    }
    return (uint16_t)(r ^ 42u);
}

static void bits_to_bytes(const uint8_t *bits, int n, uint8_t *out)
{
    memset(out, 0, (size_t)((n + 7) / 8));
    for (int i = 0; i < n; ++i) {
        if (bits[i]) {
            out[i / 8] |= (uint8_t)(0x80u >> (i % 8));
        }
    }
}

static void bytes_to_bits(const uint8_t *bytes, int n, uint8_t *bits)
{
    for (int i = 0; i < n; ++i) {
        bits[i] = (uint8_t)((bytes[i / 8] >> (7 - (i % 8))) & 1);
    }
}

/* 87-bit information word = 75 payload bits + 12 CRC bits. */
static void js8_frame_bits(const uint8_t *msg72, uint8_t i3, uint8_t *info)
{
    uint8_t bits75[75];
    for (int i = 0; i < 72; ++i) {
        bits75[i] = msg72[i];
    }
    bits75[72] = (uint8_t)((i3 >> 2) & 1);
    bits75[73] = (uint8_t)((i3 >> 1) & 1);
    bits75[74] = (uint8_t)(i3 & 1);

    uint8_t bytes[11];
    uint8_t wide[88];
    memset(wide, 0, sizeof(wide));
    memcpy(wide, bits75, 75);
    bits_to_bytes(wide, 88, bytes);
    uint16_t crc = js8_crc12(bytes, 11);

    memcpy(info, bits75, 75);
    for (int i = 0; i < 12; ++i) {
        info[75 + i] = (uint8_t)((crc >> (11 - i)) & 1);
    }
}

static bool js8_crc_ok(const uint8_t *info)
{
    uint8_t bytes[11];
    bits_to_bytes(info, 87, bytes);
    uint16_t got = (uint16_t)(((bytes[9] & 0x1F) << 7) | (bytes[10] >> 1));
    bytes[9] &= 0xE0;
    bytes[10] = 0;
    return js8_crc12(bytes, 11) == got;
}

/* --------------------------------------------------------------- LDPC code */

static void js8_ldpc_encode(const uint8_t *info, uint8_t *cw)
{
    for (int r = 0; r < 87; ++r) {
        uint8_t p = 0;
        for (int c = 0; c < 87; ++c) {
            if ((s_gen[r][c / 8] >> (7 - (c % 8))) & 1u) {
                p ^= info[c];
            }
        }
        cw[r] = p;
    }
    memcpy(cw + 87, info, 87);
}

/* Min-sum belief propagation over the (174,87) code. */
static int js8_ldpc_decode(const float *llr, uint8_t *info)
{
    static float c2b[174][3];
    static float post[174];

    for (int b = 0; b < 174; ++b) {
        c2b[b][0] = c2b[b][1] = c2b[b][2] = 0.0f;
    }

    for (int iter = 0; iter < 30; ++iter) {
        for (int c = 0; c < 87; ++c) {
            int n = s_checks[c].n;
            for (int k = 0; k < n; ++k) {
                int b = s_checks[c].bit[k];
                float ex = llr[b];
                int slot = 0;
                for (int j = 0; j < 3; ++j) {
                    if (s_bit_checks[b][j] == c) {
                        slot = j;
                        break;
                    }
                }
                for (int j = 0; j < 3; ++j) {
                    if (j != slot) {
                        ex += c2b[b][j];
                    }
                }
                float sign = 1.0f;
                float minabs = 1e9f;
                for (int j = 0; j < n; ++j) {
                    if (j == k) {
                        continue;
                    }
                    int bj = s_checks[c].bit[j];
                    float exj = llr[bj];
                    int slotj = 0;
                    for (int m = 0; m < 3; ++m) {
                        if (s_bit_checks[bj][m] == c) {
                            slotj = m;
                            break;
                        }
                    }
                    for (int m = 0; m < 3; ++m) {
                        if (m != slotj) {
                            exj += c2b[bj][m];
                        }
                    }
                    if (exj < 0.0f) { sign = -sign; }
                    float a = exj < 0 ? -exj : exj;
                    if (a < minabs) { minabs = a; }
                }
                /* LLR here is positive for a 1 bit, so odd-degree checks flip sign */
                if (n & 1) { sign = -sign; }
                c2b[b][slot] = sign * minabs * 0.7f;
                (void)ex;
            }
        }

        int bad = 0;
        for (int b = 0; b < 174; ++b) {
            post[b] = llr[b] + c2b[b][0] + c2b[b][1] + c2b[b][2];
        }
        for (int c = 0; c < 87; ++c) {
            int par = 0;
            for (int k = 0; k < s_checks[c].n; ++k) {
                par ^= (post[s_checks[c].bit[k]] > 0.0f) ? 1 : 0;
            }
            if (par) {
                bad++;
            }
        }
#ifdef JS8_DEBUG
        if (iter < 3) { fprintf(stderr, "  iter %d bad %d\n", iter, bad); }
#endif
        if (bad == 0) {
            for (int b = 0; b < 87; ++b) {
                info[b] = post[87 + b] > 0.0f ? 1 : 0;
            }
            return 1;
        }
    }
    return 0;
}

/* --------------------------------------------------------------- callsigns */

static const char s_alnum[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ /@";

static int alnum_idx(char c)
{
    const char *p = strchr(s_alnum, c);
    return p ? (int)(p - s_alnum) : 0;
}

static uint64_t pack_alnum50(const char *value)
{
    static const uint8_t radix[11] = {39, 38, 38, 2, 38, 38, 38, 2, 38, 38, 38};
    char clean[12];
    int n = 0;
    for (const char *p = value; *p && n < 11; ++p) {
        if (strchr(s_alnum, *p)) {
            clean[n++] = *p;
        }
    }
    /* insert the separators the field expects at positions 4 and 8 */
    if (n > 3 && clean[3] != '/') {
        memmove(clean + 4, clean + 3, (size_t)(n - 3));
        clean[3] = ' ';
        n++;
    }
    if (n > 7 && clean[7] != '/') {
        memmove(clean + 8, clean + 7, (size_t)(n - 7));
        clean[7] = ' ';
        n++;
    }
    while (n < 11) {
        clean[n++] = ' ';
    }
    clean[11] = '\0';
    uint64_t packed = 0;
    for (int i = 0; i < 11; ++i) {
        uint64_t digit;
        if (i == 3 || i == 7) {
            digit = (clean[i] == '/') ? 1 : 0;
        } else {
            digit = (uint64_t)alnum_idx(clean[i]);
        }
        packed = packed * radix[i] + digit;
    }
    return packed;
}

static void unpack_alnum50(uint64_t packed, char *out, size_t cap)
{
    static const uint8_t radix[11] = {39, 38, 38, 2, 38, 38, 38, 2, 38, 38, 38};
    char word[12];
    for (int i = 10; i >= 0; --i) {
        uint64_t digit = packed % radix[i];
        packed /= radix[i];
        if (i == 3 || i == 7) {
            word[i] = digit ? '/' : ' ';
        } else {
            word[i] = s_alnum[digit % 39];
        }
    }
    int n = 0;
    for (int i = 0; i < 11; ++i) {
        if (word[i] != ' ' && n + 1 < (int)cap) {
            out[n++] = word[i];
        }
    }
    out[n] = '\0';
}

/* 28-bit directed-command callsign (standard calls only). */
static uint32_t pack_call28(const char *call, bool *portable)
{
    char buf[8];
    int n = 0;
    *portable = false;
    for (const char *p = call; *p && n < 6; ++p) {
        buf[n++] = *p;
    }
    buf[n] = '\0';
    if (n >= 2 && buf[n - 2] == '/' && buf[n - 1] == 'P') {
        buf[n - 2] = '\0';
        n -= 2;
        *portable = true;
    }
    if (n < 2 || n > 6) {
        return 0;
    }
    /* six-character block, digit fixed at position 3 */
    char blk[7] = "      ";
    int digit_at = (n > 2 && call[2] >= '0' && call[2] <= '9') ? 2 : 3;
    if (digit_at == 3 && n <= 6) {
        memcpy(blk + 1, buf, (size_t)n);
    } else {
        memcpy(blk, buf, (size_t)n);
    }
    uint32_t packed = (uint32_t)alnum_idx(blk[0]);
    packed = 36u * packed + (uint32_t)alnum_idx(blk[1]);
    packed = 10u * packed + (uint32_t)(blk[2] - '0');
    packed = 27u * packed + (uint32_t)(alnum_idx(blk[3] + 10) % 27);
    packed = 27u * packed + (uint32_t)(alnum_idx(blk[4] + 10) % 27);
    packed = 27u * packed + (uint32_t)(alnum_idx(blk[5] + 10) % 27);
    return packed;
}

static void unpack_call28(uint32_t v, bool portable, char *out, size_t cap)
{
    char c5 = s_alnum[v % 27 + 10]; v /= 27;
    char c4 = s_alnum[v % 27 + 10]; v /= 27;
    char c3 = s_alnum[v % 27 + 10]; v /= 27;
    char c2 = s_alnum[v % 10];      v /= 10;
    char c1 = s_alnum[v % 36];      v /= 36;
    char c0 = s_alnum[v % 39];
    char tmp[10];
    snprintf(tmp, sizeof(tmp), "%c%c%c%c%c%c", c0, c1, c2, c3, c4, c5);
    int i = 0, j = 0;
    while (tmp[i] == ' ') { i++; }
    while (tmp[i] && j < (int)cap - 3) {
        out[j++] = tmp[i++];
    }
    while (j > 0 && out[j - 1] == ' ') { j--; }
    if (portable && j + 2 < (int)cap) {
        out[j++] = '/';
        out[j++] = 'P';
    }
    out[j] = '\0';
}

/* Maidenhead 15-bit field, same packing as JS8Call. */
static uint16_t pack_grid(const char *g)
{
    if (!g || strlen(g) < 4) {
        return 0x7FFF;
    }
    float dlong = -180.0f + 20.0f * (float)(g[0] - 'A') + 2.0f * (float)(g[2] - '0');
    float dlat = -90.0f + 10.0f * (float)(g[1] - 'A') + (float)(g[3] - '0');
    int ilong = (int)dlong;
    int ilat = (int)(dlat + 90.0f);
    return (uint16_t)(((ilong + 180) / 2) * 180 + ilat);
}

static void unpack_grid(uint16_t v, char *out, size_t cap)
{
    if (v > 180 * 180) {
        out[0] = '\0';
        return;
    }
    int dlat = (int)(v % 180) - 90;
    int dlong = ((int)(v / 180)) * 2 - 180;
    int lonf = (dlong + 180) / 20;
    int lons = ((dlong + 180) % 20) / 2;
    int latf = (dlat + 90) / 10;
    int lats = (dlat + 90) % 10;
    if (lonf < 0 || lonf > 17 || latf < 0 || latf > 17) {
        out[0] = '\0';
        return;
    }
    snprintf(out, cap, "%c%c%d%d", 'A' + lonf, 'A' + latf, lons, lats);
}

/* --------------------------------------------------------------- Huffman */

typedef struct {
    const char *code;
    char        ch;
} huff_t;

static const huff_t s_huff[] = {
    {"01", ' '}, {"100", 'E'}, {"1101", 'T'}, {"0011", 'A'}, {"11111", 'O'},
    {"11100", 'I'}, {"10111", 'N'}, {"10100", 'S'}, {"00011", 'H'},
    {"00000", 'R'}, {"111011", 'D'}, {"110011", 'L'}, {"110001", 'C'},
    {"101101", 'U'}, {"101011", 'M'}, {"001011", 'W'}, {"001001", 'F'},
    {"000101", 'G'}, {"000011", 'Y'}, {"1111011", 'P'}, {"1111001", 'B'},
    {"1110100", '.'}, {"1100101", 'V'}, {"1100100", 'K'}, {"1100001", '-'},
    {"1100000", '+'}, {"1011001", '?'}, {"1011000", '!'}, {"1010101", '"'},
    {"1010100", 'X'}, {"0010101", '0'}, {"0010100", 'J'}, {"0010001", '1'},
    {"0010000", 'Q'}, {"0001001", '2'}, {"0001000", 'Z'}, {"0000101", '3'},
    {"0000100", '5'}, {"11110101", '4'}, {"11110100", '9'}, {"11110001", '8'},
    {"11110000", '6'}, {"11101011", '7'}, {"11101010", '/'},
};
#define HUFF_COUNT ((int)(sizeof(s_huff) / sizeof(s_huff[0])))

static void huff_decode_bits(const uint8_t *bits, int n, char *out, size_t cap)
{
    int o = 0;
    for (int i = 0; i < n;) {
        int best = -1;
        int bestlen = 0;
        for (int k = 0; k < HUFF_COUNT; ++k) {
            int len = (int)strlen(s_huff[k].code);
            if (i + len > n || len <= bestlen) {
                continue;
            }
            bool match = true;
            for (int j = 0; j < len; ++j) {
                if ((s_huff[k].code[j] == '1') != (bits[i + j] != 0)) {
                    match = false;
                    break;
                }
            }
            if (match && len > bestlen) {
                best = k;
                bestlen = len;
            }
        }
        if (best < 0) {
            /* padding: a zero followed by ones */
            break;
        }
        if (o + 1 < (int)cap) {
            out[o++] = s_huff[best].ch;
        }
        i += bestlen;
    }
    out[o] = '\0';
}

static int huff_pack_text(const char *text, uint8_t *bits, int cap)
{
    int n = 0;
    for (const char *p = text; *p && n < cap; ++p) {
        char c = *p;
        if (c >= 'a' && c <= 'z') {
            c = (char)(c - 'a' + 'A');
        }
        const char *code = NULL;
        for (int k = 0; k < HUFF_COUNT; ++k) {
            if (s_huff[k].ch == c) {
                code = s_huff[k].code;
                break;
            }
        }
        if (!code) {
            continue;
        }
        for (const char *q = code; *q && n < cap; ++q) {
            bits[n++] = (uint8_t)(*q - '0');
        }
    }
    return n;
}

/* ------------------------------------------------------------- frame build */

static void msg72_set(uint8_t *bits, int start, int len, uint64_t value)
{
    for (int i = 0; i < len; ++i) {
        bits[start + i] = (uint8_t)((value >> (len - 1 - i)) & 1);
    }
}

#ifdef DSP_ENABLE_ENCODE
static void pack_heartbeat(const char *call, const char *grid, bool cq,
                           uint8_t *msg72, uint8_t *i3)
{
    uint16_t num = pack_grid(grid);
    if (cq) {
        num |= 1u << 15;
    }
    msg72_set(msg72, 0, 3, 0);                        /* heartbeat */
    msg72_set(msg72, 3, 50, pack_alnum50(call));
    msg72_set(msg72, 53, 11, (uint64_t)((num >> 5) & 0x7FF));
    msg72_set(msg72, 64, 5, (uint64_t)(num & 0x1F));
    msg72_set(msg72, 69, 3, 0);                       /* CQ/HB variant */
    *i3 = 3;                                          /* first + last */
}

static void pack_directed(const char *from, const char *to, int cmd, int num,
                          uint8_t *msg72, uint8_t *i3)
{
    bool pf = false, pt = false;
    uint32_t f = pack_call28(from, &pf);
    uint32_t t = pack_call28(to, &pt);
    msg72_set(msg72, 0, 3, 3);                        /* directed */
    msg72_set(msg72, 3, 28, f);
    msg72_set(msg72, 31, 28, t);
    msg72_set(msg72, 59, 5, (uint64_t)(cmd & 31));
    msg72_set(msg72, 64, 1, pf ? 1 : 0);
    msg72_set(msg72, 65, 1, pt ? 1 : 0);
    msg72_set(msg72, 66, 6, (uint64_t)(num & 63));
    *i3 = 3;
}

static void pack_data(const char *text, uint8_t *msg72, uint8_t *i3)
{
    uint8_t body[64];
    memset(body, 0, sizeof(body));
    body[0] = 1;                                      /* data frame */
    body[1] = 0;                                      /* Huffman */
    int n = huff_pack_text(text, body + 2, 60);
    /* pad: one zero then all ones */
    for (int i = 2 + n; i < 72; ++i) {
        body[i] = (i == 2 + n) ? 0 : 1;
    }
    memcpy(msg72, body, 72);
    *i3 = 4;                                          /* TX_DATA */
}
#endif

/* ------------------------------------------------------------ modulation */

static const uint8_t s_costas[7] = {4, 2, 5, 6, 1, 3, 0};

static void js8_tones_from_cw(const uint8_t *cw, uint8_t *tones)
{
    int bit = 0;
    for (int s = 0; s < JS8_SYMS; ++s) {
        if (s < 7) {
            tones[s] = s_costas[s];
        } else if (s < 36) {
            tones[s] = (uint8_t)((cw[bit] << 2) | (cw[bit + 1] << 1) | cw[bit + 2]);
            bit += 3;
        } else if (s < 43) {
            tones[s] = s_costas[s - 36];
        } else if (s < 72) {
            tones[s] = (uint8_t)((cw[bit] << 2) | (cw[bit + 1] << 1) | cw[bit + 2]);
            bit += 3;
        } else {
            tones[s] = s_costas[s - 72];
        }
    }
}

#ifdef DSP_ENABLE_ENCODE
int js8_selftest(void)
{
    uint32_t st = 12345;
    for (int trial = 0; trial < 20; ++trial) {
        uint8_t info[87], cw[174], back[87];
        float llr[174];
        for (int i = 0; i < 87; ++i) {
            st = st * 1103515245u + 12345u;
            info[i] = (uint8_t)((st >> 16) & 1);
        }
        js8_ldpc_encode(info, cw);
        int synd = 0;
        for (int c = 0; c < 87; ++c) {
            int par = 0;
            for (int k = 0; k < s_checks[c].n; ++k) {
                par ^= cw[s_checks[c].bit[k]];
            }
            synd += par;
        }
        if (synd != 0) {
            fprintf(stderr, "selftest syndrome %d trial %d\n", synd, trial);
            return -1000;
        }
        for (int i = 0; i < 174; ++i) {
            llr[i] = cw[i] ? 2.0f : -2.0f;
        }
        if (!js8_ldpc_decode(llr, back)) {
            return -1 - trial;
        }
        if (memcmp(info, back, 87) != 0) {
            return 100 + trial;
        }
    }
    return 0;
}

static size_t js8_modulate(const uint8_t *tones, int16_t *out, size_t cap,
                           int fs, float f0, float amp)
{
    int spb = (int)((float)fs * 0.16f + 0.5f);   /* 1280 samples at 8 kHz */
    float spacing = 1.0f / 0.16f;
    if ((size_t)spb * JS8_SYMS > cap) {
        return 0;
    }
    float phase = 0.0f;
    size_t o = 0;
    for (int s = 0; s < JS8_SYMS; ++s) {
        float f = f0 + (float)tones[s] * spacing;
        float dw = 2.0f * (float)M_PI * f / (float)fs;
        for (int i = 0; i < spb; ++i) {
            float edge = 1.0f;
            if (i < 8) { edge = (float)i / 8.0f; }
            else if (i >= spb - 8) { edge = (float)(spb - 1 - i) / 8.0f; }
            out[o++] = (int16_t)(amp * edge * cosf(phase));
            phase += dw;
            if (phase > 2.0f * (float)M_PI) {
                phase -= 2.0f * (float)M_PI;
            }
        }
    }
    return o;
}

static size_t js8_send(const uint8_t *msg72, uint8_t i3, int16_t *out,
                       size_t cap, int fs, float f0, float amp)
{
    uint8_t info[87];
    uint8_t cw[174];
    uint8_t tones[79];
    js8_frame_bits(msg72, i3, info);
    js8_ldpc_encode(info, cw);
    js8_tones_from_cw(cw, tones);
    return js8_modulate(tones, out, cap, fs, f0, amp);
}

size_t js8_encode_heartbeat(const char *call, const char *grid, bool cq,
                            int16_t *out, size_t cap, int fs, float f0, float amp)
{
    uint8_t msg72[72];
    uint8_t i3;
    memset(msg72, 0, sizeof(msg72));
    pack_heartbeat(call, grid, cq, msg72, &i3);
    return js8_send(msg72, i3, out, cap, fs, f0, amp);
}

size_t js8_encode_directed(const char *from, const char *to, int cmd, int num,
                           int16_t *out, size_t cap, int fs, float f0, float amp)
{
    uint8_t msg72[72];
    uint8_t i3;
    memset(msg72, 0, sizeof(msg72));
    pack_directed(from, to, cmd, num, msg72, &i3);
    return js8_send(msg72, i3, out, cap, fs, f0, amp);
}

size_t js8_encode_data(const char *text, int16_t *out, size_t cap, int fs,
                       float f0, float amp)
{
    uint8_t msg72[72];
    uint8_t i3;
    memset(msg72, 0, sizeof(msg72));
    pack_data(text, msg72, &i3);
    return js8_send(msg72, i3, out, cap, fs, f0, amp);
}
#endif

/* ---------------------------------------------------------------- receive */

static const char *s_cmds[] = {
    "SNR?", "DIT DIT", "NACK", "HEARING?", "GRID?", ">", "STATUS?", "STATUS",
    "HEARING", "MSG", "MSG TO:", "QUERY", "QUERY MSGS", "QUERY CALL", "ACK",
    "GRID", "INFO?", "INFO", "FB", "HW CPY?", "SK", "RR", "QSL?", "QSL",
    "CMD", "SNR", "NO", "YES", "73", "HEARTBEAT SNR", "AGN?", " ",
};

static void unpack_frame(const uint8_t *info, dsp_result_t *r)
{
    uint8_t msg72[72];
    memcpy(msg72, info, 72);
    int ftype = (msg72[0] << 2) | (msg72[1] << 1) | msg72[2];
    char call[16];
    call[0] = '\0';

    if (ftype == 0 || ftype == 1 || ftype == 2) {
        uint64_t packed = 0;
        for (int i = 3; i < 53; ++i) {
            packed = (packed << 1) | msg72[i];
        }
        unpack_alnum50(packed, call, sizeof(call));
        uint16_t num11 = 0;
        for (int i = 53; i < 64; ++i) {
            num11 = (uint16_t)((num11 << 1) | msg72[i]);
        }
        uint16_t num5 = 0;
        for (int i = 64; i < 69; ++i) {
            num5 = (uint16_t)((num5 << 1) | msg72[i]);
        }
        uint16_t num = (uint16_t)((num11 << 5) | num5);
        char grid[8] = "";
        if (ftype == 0) {
            unpack_grid((uint16_t)(num & 0x7FFF), grid, sizeof(grid));
            bool cq = (num & 0x8000) != 0;
            snprintf(r->call, sizeof(r->call), "%s", call);
            snprintf(r->grid, sizeof(r->grid), "%s", grid);
            if (grid[0]) {
                snprintf(r->msg, sizeof(r->msg), "%s%s %s", cq ? "CQ " : "",
                         call, grid);
            } else {
                snprintf(r->msg, sizeof(r->msg), "%s%s", cq ? "CQ " : "", call);
            }
        } else {
            snprintf(r->call, sizeof(r->call), "%s", call);
            snprintf(r->msg, sizeof(r->msg), "%s", call);
        }
        return;
    }

    if (ftype == 3) {
        uint32_t from = 0, to = 0;
        for (int i = 3; i < 31; ++i) {
            from = (from << 1) | msg72[i];
        }
        for (int i = 31; i < 59; ++i) {
            to = (to << 1) | msg72[i];
        }
        int cmd = 0;
        for (int i = 59; i < 64; ++i) {
            cmd = (cmd << 1) | msg72[i];
        }
        bool pf = msg72[64] != 0;
        bool pt = msg72[65] != 0;
        int num = 0;
        for (int i = 66; i < 72; ++i) {
            num = (num << 1) | msg72[i];
        }
        char f[16], t[16];
        unpack_call28(from, pf, f, sizeof(f));
        unpack_call28(to, pt, t, sizeof(t));
        const char *cmd_s = (cmd >= 0 && cmd < 32) ? s_cmds[cmd] : "?";
        if (num || cmd == 25 || cmd == 29) {
            snprintf(r->msg, sizeof(r->msg), "%s > %s %s %d", f, t, cmd_s,
                     num - 31);
        } else {
            snprintf(r->msg, sizeof(r->msg), "%s > %s %s", f, t, cmd_s);
        }
        snprintf(r->call, sizeof(r->call), "%s", f);
        snprintf(r->info, sizeof(r->info), "%s", t);
        return;
    }

    if (ftype == 4) {
        uint8_t bits[72];
        int nbits = 70;
        for (int i = 0; i < 70; ++i) {
            bits[i] = msg72[i + 2];
        }
        /* strip the "0 followed by ones" padding */
        while (nbits > 0 && bits[nbits - 1]) {
            nbits--;
        }
        if (nbits > 0) {
            nbits--;
        }
        char text[40];
        if (msg72[1] == 0) {
            huff_decode_bits(bits, nbits, text, sizeof(text));
        } else {
            text[0] = '\0';
        }
        if (text[0]) {
            snprintf(r->msg, sizeof(r->msg), "%s", text);
        } else {
            snprintf(r->msg, sizeof(r->msg), "DATA");
        }
        return;
    }
    snprintf(r->msg, sizeof(r->msg), "FRAME %d", ftype);
}

static inline int wf_at(const ftx_waterfall_t *wf, int t_sub, int bin, int f_sub)
{
    int block = t_sub / wf->time_osr;
    int ts = t_sub % wf->time_osr;
    int off = block * wf->block_stride +
              (ts * wf->freq_osr + f_sub) * wf->num_bins + bin;
    return wf->mag[off];
}

int js8_decode(const void *wf_ptr, dsp_result_t *out, int max)
{
    const ftx_waterfall_t *wf = (const ftx_waterfall_t *)wf_ptr;
    if (!wf || wf->num_blocks < 79) {
        return 0;
    }
    int nb = wf->num_bins;
    int tb = wf->num_blocks * wf->time_osr;
    int tos = wf->time_osr;
    int fos = wf->freq_osr;

    typedef struct { int t, f; float score; } cand_t;
    cand_t best[12];
    int nbest = 0;

    for (int t = 0; t + 79 * tos <= tb; ++t) {
        for (int f = 0; f + 8 <= nb; ++f) {
            float s = 0.0f;
            for (int k = 0; k < 21; ++k) {
                int sym = (k < 7) ? k : (k < 14 ? 36 + (k - 7) : 72 + (k - 14));
                int tt = t + sym * tos + tos;
                int ff = f + (int)s_costas[k % 7];
                s += (float)wf_at(wf, tt, ff, 0) * 0.5f - 120.0f;
            }
            if (s < -1e6f) {
                continue;
            }
            int pos = nbest;
            for (int i = 0; i < nbest; ++i) {
                if (s > best[i].score) {
                    pos = i;
                    break;
                }
            }
            if (pos < 12) {
                if (nbest < 12) {
                    nbest++;
                }
                for (int i = nbest - 1; i > pos; --i) {
                    best[i] = best[i - 1];
                }
                best[pos].t = t;
                best[pos].f = f;
                best[pos].score = s;
            }
        }
    }

    int got = 0;
    float floor_score = (nbest > 0) ? (best[0].score - 300.0f) : 0.0f;
    for (int ci = 0; ci < nbest && got < max; ++ci) {
        cand_t c = best[ci];
        if (c.score < floor_score) {
            break;
        }
        bool dup = false;
        for (int j = 0; j < ci; ++j) {
            if (abs(best[j].t - c.t) < 2 * tos && abs(best[j].f - c.f) < 2) {
                dup = true;
                break;
            }
        }
        if (dup) {
            continue;
        }

        static float llr[174];
        int bit = 0;
        for (int s = 0; s < JS8_SYMS; ++s) {
            if (s < 7 || (s >= 36 && s < 43) || s >= 72) {
                continue;
            }
            int tt = c.t + s * tos + tos;
            float p[8];
            for (int tone = 0; tone < 8; ++tone) {
                int ff = c.f + tone;
                p[tone] = (ff < nb) ? ((float)wf_at(wf, tt, ff, 0) * 0.5f - 120.0f)
                                    : -120.0f;
            }
            for (int k = 0; k < 3; ++k) {
                float one = -1e9f, zero = -1e9f;
                for (int tone = 0; tone < 8; ++tone) {
                    if ((tone >> (2 - k)) & 1) {
                        if (p[tone] > one) { one = p[tone]; }
                    } else if (p[tone] > zero) {
                        zero = p[tone];
                    }
                }
                llr[bit++] = one - zero;
            }
        }

        uint8_t info[87];
        int okbp = js8_ldpc_decode(llr, info);
        int okcrc = okbp ? js8_crc_ok(info) : 0;
#ifdef JS8_DEBUG
        fprintf(stderr, "cand t=%d f=%d score=%.0f bp=%d crc=%d llr0=%.1f\n",
                c.t, c.f, c.score, okbp, okcrc, llr[0]);
#endif
        if (!okbp) {
            continue;
        }
        if (!okcrc) {
            continue;
        }
        dsp_result_t *r = &out[got];
        memset(r, 0, sizeof(*r));
        unpack_frame(info, r);
        if (!r->msg[0]) {
            continue;
        }
        r->df_hz = (int16_t)((float)c.f * 6.25f + 200.0f);
        r->dt_ms = (int16_t)((float)c.t / (float)tos * 160.0f);
        r->snr = (int16_t)(c.score / 21.0f + 60.0f);
        got++;
    }
    return got;
}
