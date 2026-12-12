/*
 * nano7_avcbits.c -- bitstream reader of the S5L8740 H.264 engine. See the header
 * for the register contract and what is measured versus inferred.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "nano7_avcbits.h"
#include <string.h>

void avcb_init(AvcBits *s, avcb_fetch_fn fetch, void *opaque)
{
    memset(s, 0, sizeof *s);
    s->fetch = fetch; s->opaque = opaque;
}

/* next RBSP byte: drops the 0x03 of a 00 00 03 sequence; past the end reads 0 */
static int next_byte(AvcBits *s, uint8_t *b)
{
    for (;;) {
        uint32_t lim = (s->page << 10) + s->end;
        if (s->cur >= lim || !s->fetch || s->fetch(s->opaque, s->cur, b)) { *b = 0; s->overrun += 8; return 0; }
        s->cur++;
        if (s->zeros >= 2 && *b == 0x03) { s->zeros = 0; continue; }
        s->zeros = *b == 0 ? s->zeros + 1 : 0;
        return 1;
    }
}

static void refill(AvcBits *s, int need)
{
    while (s->nacc < need) {
        uint8_t b; next_byte(s, &b);
        s->acc |= (uint32_t)b << (24 - s->nacc);
        s->nacc += 8;
    }
}

/* n = 0..31 */
static uint32_t get_bits(AvcBits *s, int n)
{
    if (n <= 0) return 0;
    uint32_t v;
    if (n <= 24) {
        refill(s, n);
        v = s->acc >> (32 - n);
        s->acc <<= n; s->nacc -= n;
        return v;
    }
    v = get_bits(s, 16) << (n - 16);
    return v | get_bits(s, n - 16);
}

static uint32_t peek_bit(AvcBits *s) { refill(s, 1); return s->acc >> 31; }

static void arm_input(AvcBits *s)
{
    s->cur = (s->page << 10) + s->start;
    s->zeros = 0; s->acc = 0; s->nacc = 0; s->overrun = 0;
}

/* Exp-Golomb: short form when the code number fits 13 bits (n <= 12) */
static void exp_golomb(AvcBits *s, uint32_t cmd)
{
    int n = 0;
    while (n < 32 && peek_bit(s) == 0) { get_bits(s, 1); n++; }
    if (n > 12) { s->eg = 0x80u | 0x40u | (uint32_t)(n & 0x3f); return; }
    uint32_t k = (get_bits(s, n + 1)) - 1;                      /* code number */
    uint32_t len = (uint32_t)(2 * n + 1);
    if ((cmd & 3) == 3) {
        int32_t v = (k & 1) ? (int32_t)((k + 1) >> 1) : -(int32_t)(k >> 1);
        s->eg = ((uint32_t)v << 8) | 0x80u | len;
    } else {
        s->eg = (k << 8) | 0x80u | len;
    }
}

int avcb_read(AvcBits *s, uint32_t off, uint32_t *val)
{
    if (off >= 0x1400 && off < 0x1480) { *val = get_bits(s, (int)((off - 0x1400) >> 2)); return 1; }
    switch (off) {
    case 0x1004: *val = s->r1004 & ~1u; return 1;   /* reset completes at once */
    case 0x107c: *val = s->eg; return 1;
    case 0x1200: *val = s->page; return 1;
    case 0x180c: *val = s->start; return 1;
    case 0x1810: *val = s->end; return 1;
    case 0x1804: *val = s->r1804; return 1;
    case 0x1814: *val = s->r1814; return 1;
    case 0x1818: *val = s->r1818; return 1;
    case 0x1600: *val = s->r1600; return 1;
    case 0x1628: *val = s->hdr; return 1;
    default: return 0;
    }
}

int avcb_write(AvcBits *s, uint32_t off, uint32_t val)
{
    switch (off) {
    case 0x1004: s->r1004 = val; return 1;
    case 0x1078: if ((val & 3) == 1 || (val & 3) == 3) exp_golomb(s, val); return 1;   /* 0 = hand the stream to the engine */
    case 0x1200: s->page = val & 0x3fffff; return 1;
    case 0x180c: s->start = val & 0x7fffff; return 1;
    case 0x1810: s->end = val & 0x7fffff; return 1;
    case 0x1814: s->r1814 = val; return 1;
    case 0x1818: s->r1818 = val; return 1;
    case 0x1804: s->r1804 = val; if (val & 1) arm_input(s); return 1;
    case 0x1600:
        s->r1600 = val;
        if ((val & 0xfff) == 0x801) {
            uint32_t b = get_bits(s, 8);
            s->hdr = 0x100u | (b & 0x7f);
        }
        return 1;
    case 0x1628: s->hdr = (s->hdr & ~0x1ffu) | (val & 0x1ffu); return 1;
    default: return 0;
    }
}
