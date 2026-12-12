/*
 * avcdec_test.c -- drive the H.264 engine model (machine/hw/arm/nano7_avcdec.c) the way
 * the stock driver does and print the MD5 of every decoded picture, read back from the
 * NV12 buffers in fake guest memory and repacked as yuv420p (ffmpeg framemd5's layout).
 * tools/avcdec-test.sh compares the sorted list with ffmpeg's own decode.
 *
 *   avcdec_test FILE.264
 *
 * Per NAL (stock driver, decompiled): +0x1004 reset, +0x1200 input page, +0x180c/+0x1810
 * window, +0x1804 |= 1, +0x1600 = 0x801, poll +0x1628 bit8. Per picture: Y/C buffers into
 * +0x120c+4i / +0x125c+4i (>>10), +0x106c = Y id | C id << 8, +0x1078 = 0, +0x1000 = 1,
 * wait for the IRQ, read +0x1074 and write it back, +0x10c0 = 0.
 * Checks, each a FAIL line: IRQ raised and +0x1074 == 1 after every kick; the picture is
 * in its buffers by the time the IRQ is seen (one new picture per kick); IRQ dropped by
 * the acknowledge.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "../machine/hw/arm/nano7_avcdec.h"
#include <libavutil/md5.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MEM   (8u << 20)
#define INPUT 0x400u                       /* NAL copied here: page 1 */
#define SLOTS 20u
#define YBUF(i) (0x100000u + (i) * 0x40000u)
#define CBUF(i) (YBUF(i) + 0x20000u)
static uint8_t *mem;
static int irq_line;

static int fetch(void *o, uint32_t p, uint8_t *b) { (void)o; if (p >= MEM) return -1; *b = mem[p]; return 0; }
static int store(void *o, uint32_t p, const uint8_t *b, uint32_t n)
{ (void)o; if (p >= MEM || n > MEM - p) return -1; memcpy(mem + p, b, n); return 0; }
static void irq(void *o, int l) { (void)o; irq_line = l; }

static int fails;
#define FAIL(...) do { printf("FAIL "); printf(__VA_ARGS__); printf("\n"); fails++; } while (0)

/* sps width/height are not parsed here: the caller passes them */
static void md5_picture(uint32_t i, int w, int h, char out[33])
{
    int W = (w + 15) & ~15, cw = (w + 1) / 2, ch = (h + 1) / 2;
    size_t n = (size_t)w * h + 2 * (size_t)cw * ch;
    uint8_t *b = malloc(n), *p = b, d[16];
    for (int y = 0; y < h; y++, p += w) memcpy(p, mem + YBUF(i) + y * W, w);
    for (int c = 0; c < 2; c++)
        for (int y = 0; y < ch; y++)
            for (int x = 0; x < cw; x++) *p++ = mem[CBUF(i) + y * W + 2 * x + c];
    av_md5_sum(d, b, (int)n);
    for (int k = 0; k < 16; k++) sprintf(out + 2 * k, "%02x", d[k]);
    free(b);
}

int main(int argc, char **argv)
{
    if (argc != 4) { fprintf(stderr, "usage: avcdec_test FILE.264 WIDTH HEIGHT\n"); return 2; }
    int w = atoi(argv[2]), h = atoi(argv[3]);
    FILE *fp = fopen(argv[1], "rb");
    if (!fp) { perror(argv[1]); return 2; }
    static uint8_t file[16 << 20];
    size_t len = fread(file, 1, sizeof file, fp); fclose(fp);
    mem = calloc(1, MEM);
    static AvcDec S;
    if (avcd_init(&S, fetch, store, irq, NULL)) { printf("FAIL init\n"); return 1; }

    /* split Annex B */
    size_t i = 0, pic = 0;
    while (i + 3 < len) {
        size_t a = i;
        while (a + 3 < len && !(file[a] == 0 && file[a + 1] == 0 && file[a + 2] == 1)) a++;
        if (a + 3 >= len) break;
        a += 3;
        size_t b = a;
        while (b + 3 <= len && !(file[b] == 0 && file[b + 1] == 0 && (file[b + 2] == 1 || (file[b + 2] == 0 && b + 3 < len && file[b + 3] == 1)))) b++;
        if (b + 3 > len) b = len;
        size_t n = b - a;
        i = b;
        if (n == 0 || n > (6u << 20)) continue;

        memcpy(mem + INPUT, file + a, n);
        avcd_write(&S, 0x1004, 0x7ff);
        while (avcd_read(&S, 0x1004) & 1) ;
        avcd_write(&S, 0x1200, INPUT >> 10);
        avcd_write(&S, 0x180c, INPUT & 0x3ff);
        avcd_write(&S, 0x1810, (INPUT & 0x3ff) + (uint32_t)n);
        avcd_write(&S, 0x1628, avcd_read(&S, 0x1628) & ~0x1ffu);
        avcd_write(&S, 0x1814, 0x20);
        avcd_write(&S, 0x1818, 8);
        avcd_write(&S, 0x1804, avcd_read(&S, 0x1804) | 1);
        avcd_write(&S, 0x1600, (avcd_read(&S, 0x1600) & ~0xfffu) | 0x801);
        uint32_t hdr = avcd_read(&S, 0x1628);
        if (!(hdr & 0x100)) FAIL("NAL header not ready");
        uint32_t type = hdr & 0x1f;
        if (type != 1 && type != 5) continue;

        uint32_t slot = (uint32_t)(pic % SLOTS), before = S.written;
        avcd_write(&S, 0x120c + 4 * slot, YBUF(slot) >> 10);
        avcd_write(&S, 0x125c + 4 * slot, CBUF(slot) >> 10);
        avcd_write(&S, 0x106c, (3 + slot) | (23 + slot) << 8);
        avcd_write(&S, 0x1078, 0);
        avcd_write(&S, 0x1000, 1);
        uint32_t st = avcd_read(&S, 0x1074);
        if (!irq_line) FAIL("picture %zu: no IRQ", pic);
        if (st != 1) FAIL("picture %zu: status 0x%x", pic, st);
        avcd_write(&S, 0x1074, st);
        avcd_write(&S, 0x10c0, 0);
        if (irq_line) FAIL("picture %zu: IRQ still high after ack", pic);
        if (avcd_read(&S, 0x1074) != 0) FAIL("picture %zu: status not cleared", pic);
        if (S.written != before + 1) FAIL("picture %zu: %u pictures written by this kick", pic, S.written - before);
        char m[33]; md5_picture(slot, w, h, m);
        printf("%s\n", m);
        pic++;
    }
    fprintf(stderr, "pictures %u written %u multislice %u errors %u params %u\n",
            S.pictures, S.written, S.multislice, S.errors, S.params);
    if (S.errors) FAIL("%u decoder errors", S.errors);
    avcd_free(&S);
    return fails ? 1 : 0;
}
