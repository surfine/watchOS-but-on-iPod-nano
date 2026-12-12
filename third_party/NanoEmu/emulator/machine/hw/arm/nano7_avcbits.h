/*
 * nano7_avcbits.h -- bitstream reader of the S5L8740 H.264 engine (0x38f00000).
 *
 * Plain C99 with no QEMU dependency: nano7_avc.c wraps it as a sysbus device and
 * tools/avcbits_test.c drives it on the host. The register contract is taken from
 * the stock RetailOS driver (decompiled with Ghidra):
 *
 *   +0x1004 W  reset bits; R bit0 = reset busy             (measured: driver polls bit0 == 0)
 *   +0x1078 W  Exp-Golomb command: 1 = ue(v), 3 = se(v)    (measured);
 *              0 is written just before the decode kick and reads nothing     (measured)
 *   +0x107c R  bit7 done, bit6 long code, [5:0] length;     (measured: driver's decoding)
 *              short code: value in [20:8] (ue) / [31:8] signed (se), [5:0] = bits used;
 *              long code: [5:0] = n leading zeros consumed, the caller then reads
 *              +0x1400 + 4*((n+1)&31) and subtracts 1
 *   +0x1400 + 4*n  R  next n bits (n = 1..31), MSB first   (measured: u(1)/u(4)/u(8) uses)
 *   +0x1200 W  input page: physical address >> 10          (measured: offset kept in struct+0xb8 = 0x1200)
 *   +0x180c W  input start, byte offset from the page       (measured)
 *   +0x1810 W  input end, byte offset from the page         (measured)
 *   +0x1804 W  bit0 = arm input                             (measured)
 *   +0x1600 W  (x & ~0xfff) + 0x801 = parse the NAL header  (measured; meaning of 0x801 inferred)
 *   +0x1628 R  bit8 done, [6:5] nal_ref_idc, [4:0] nal_unit_type (measured)
 *
 * Inferred, not measured: the reader removes emulation-prevention bytes (00 00 03),
 * because the driver's own bit counter (struct+0xd4) counts RBSP bits; the split
 * between short and long codes (any split gives the driver the same values).
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef NANO7_AVCBITS_H
#define NANO7_AVCBITS_H
#include <stdint.h>

typedef int (*avcb_fetch_fn)(void *opaque, uint32_t phys, uint8_t *byte);

typedef struct AvcBits {
    avcb_fetch_fn fetch; void *opaque;
    uint32_t page, start, end;      /* +0x1200, +0x180c, +0x1810 */
    uint32_t cur;                   /* next byte (physical address) */
    uint32_t zeros;                 /* consecutive 0x00 bytes just delivered (EPB detection) */
    uint32_t acc; int nacc;         /* up to 32 buffered bits, MSB first */
    uint32_t hdr;                   /* +0x1628 */
    uint32_t eg;                    /* +0x107c */
    uint32_t r1004, r1804, r1600, r1814, r1818;
    uint32_t overrun;               /* bits asked for past the end of the input */
} AvcBits;

void avcb_init(AvcBits *s, avcb_fetch_fn fetch, void *opaque);
/* 1 if the offset belongs to the reader (then *val is set), 0 to leave it to the caller */
int avcb_read(AvcBits *s, uint32_t off, uint32_t *val);
int avcb_write(AvcBits *s, uint32_t off, uint32_t val);
#endif
