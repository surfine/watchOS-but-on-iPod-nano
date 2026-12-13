/*
 * nano7_avcdec.h -- S5L8740 H.264 engine (0x38f00000, IRQ 35), high-level model.
 *
 * Plain C99 plus libavcodec, no QEMU dependency: nano7_avc.c wraps it as a sysbus
 * device and tools/avcdec_test.c drives it on the host. The register contract comes
 * from the stock RetailOS driver (Ghidra) and agrees with upstream NanoEmu's
 * docs/research/h264-emulator-spec.md, which proposes this same approach (hand the
 * slices to host libavcodec, write the picture into guest memory, raise IRQ 35).
 *
 * Registers (offsets from 0x38f00000):
 *   bitstream reader (+0x1004, +0x1078/+0x107c, +0x1200, +0x1400.., +0x1600, +0x1628,
 *   +0x1804..+0x1818): nano7_avcbits.c, unchanged.
 *   +0x1200 + 4*id  buffer address table, id 0..102, value = physical address >> 10.
 *                   id 0 is the input page, 1-2 work buffers, 3-22 Y, 23-42 C,
 *                   43-62 aux, 63-102 a second output       (measured: init 0x08493550)
 *   +0x106c W       current picture: [7:0] Y id, [15:8] C id  (measured: 0x084933bc)
 *   +0x1000 W       1 = decode the slice whose NAL header was parsed last  (measured)
 *   +0x1074 R/W     result: 1 = done; bits 1..7 errors; the driver writes back what
 *                   it read to clear                       (measured: 0x08495b30)
 *   +0x10b8         bit4 malformed stream, cleared by the ISR    (measured)
 *   +0x10c0 W       0 = acknowledge, drops IRQ 35            (measured: 0x0849716c)
 * Every other offset is plain storage, so the driver's register save/restore
 * (+0x000..0x340, +0x400..0xd00, +0x1200..0x1400) reads back what it wrote.
 *
 * Output: NV12 (Y plane, then interleaved Cb/Cr), width and height rounded up to
 * 16, stride = rounded width. The engine's real layout (stride, tiling, Cb/Cr
 * order) is NOT known; in the emulator only our own watchOS driver reads these
 * planes, so this is the contract for it, to be checked on the device.
 *
 * Each kick decodes one slice; the whole picture (all slices so far) is written after
 * every slice, so it is complete after the last one. `multislice` counts the slices
 * after the first of a picture.
 * Limits (stated, not hidden): one stream at a time (the host decoder keeps its own
 * reference pictures, so the guest's reference lists (+0x100..) are not used, and a
 * second interleaved stream would corrupt the first); progressive frames only.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef NANO7_AVCDEC_H
#define NANO7_AVCDEC_H
#include <stdint.h>
#include "nano7_avcbits.h"

#define AVCD_SIZE  0x4000u

typedef int  (*avcd_write_fn)(void *opaque, uint32_t phys, const uint8_t *buf, uint32_t len);
typedef void (*avcd_irq_fn)(void *opaque, int level);

typedef struct AvcDec {
    AvcBits bits;
    avcb_fetch_fn fetch; avcd_write_fn store; avcd_irq_fn irq; void *opaque;
    uint32_t regs[AVCD_SIZE / 4];
    uint8_t *nal; uint32_t nal_len, nal_cap;   /* NAL whose header was parsed last */
    uint32_t nal_type;
    void *codec;                               /* AVCodecContext *, opaque here */
    void *pkt, *frame;
    void *cur;                                 /* AVFrame the decoder took for this packet */
    uint8_t *params_buf; uint32_t params_len;  /* SPS/PPS waiting for the next slice */
    int irq_level;
    /* counters, for logs and tests */
    uint32_t pictures, written, multislice, errors, params;
} AvcDec;

int  avcd_init(AvcDec *s, avcb_fetch_fn fetch, avcd_write_fn store, avcd_irq_fn irq, void *opaque);
void avcd_reset(AvcDec *s);
void avcd_free(AvcDec *s);
uint32_t avcd_read(AvcDec *s, uint32_t off);
void avcd_write(AvcDec *s, uint32_t off, uint32_t val);
#endif
