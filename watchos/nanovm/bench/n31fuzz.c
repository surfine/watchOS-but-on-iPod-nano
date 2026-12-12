/*
 * n31fuzz.c -- boundary and fuzz tests for the LZ4 codec extracted from
 * n31_zpager.c. Build with -fsanitize=address,undefined.
 *
 * Checks:
 *  A. compressor never writes past dst_cap (guard bytes after a cap-sized buffer)
 *  B. compressor never reads past the 4096-byte source page (ASan)
 *  C. round trip is exact for every page that compresses
 *  D. decompressor rejects corrupted / truncated input without overrunning
 *     its 4096-byte output (ASan) -- it must never crash the kernel
 *  E. output is valid standard LZ4 (official LZ4_decompress_safe agrees)
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../third_party/lz4/lz4.h"
#include "../src/n31lz4_extract.c"

static uint64_t rs = 88172645463325252ull;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (uint32_t)rs; }

static void gen(uint8_t *p, int kind)
{
    switch (kind % 8) {
    case 0: for (int i = 0; i < 4096; i++) p[i] = (uint8_t)rnd(); break;          /* random */
    case 1: memset(p, 0, 4096); for (int k = rnd() % 64; k; k--) p[rnd() % 4096] = (uint8_t)rnd(); break;
    case 2: for (int i = 0; i < 4096; i += 4) { uint32_t v = (rnd() & 1) ? 0x1c000000u + (rnd() & 0xffc) : 0; memcpy(p + i, &v, 4); } break;
    case 3: { int per = 1 + rnd() % 300; for (int i = 0; i < 4096; i++) p[i] = (uint8_t)(i % per); } break;
    case 4: for (int i = 0; i < 4096; i++) p[i] = (uint8_t)((rnd() % 7) ? p[i ? i - 1 : 0] : rnd()); break;
    case 5: { /* incompressible head, compressible tail: stresses the cap check */
        int cut = rnd() % 4096; for (int i = 0; i < 4096; i++) p[i] = i < cut ? (uint8_t)rnd() : 0x41; } break;
    case 6: { /* long literal runs between short matches */
        for (int i = 0; i < 4096; i++) p[i] = (uint8_t)rnd();
        for (int k = 0; k < 20; k++) { int a = rnd() % 4000, b = rnd() % 4000, n = 4 + rnd() % 40;
            if (a + n < 4096 && b + n < 4096) memmove(p + a, p + b, n); } } break;
    default: { uint8_t v = (uint8_t)rnd(); memset(p, v, 4096); p[4095] ^= 1; } break;
    }
}

int main(int argc, char **argv)
{
    long iters = argc > 1 ? atol(argv[1]) : 200000;
    uint8_t *src = malloc(4096), *out = malloc(4096), *ref = malloc(4096);
    uint32_t bad_cap = 0, bad_rt = 0, bad_std = 0, comp_ok = 0, rej = 0, caps[4] = { 2046, 1024, 64, 3072 };
    for (long it = 0; it < iters; it++) {
        gen(src, (int)(it % 8) + (int)(rnd() % 2) * 8);
        uint32_t cap = caps[rnd() % 4];
        uint8_t *dst = malloc(cap + 16);       /* exactly cap bytes + guard */
        memset(dst + cap, 0xee, 16);
        uint32_t n = n31_lz4_compress_4k(src, dst, cap);
        for (int g = 0; g < 16; g++) if (dst[cap + g] != 0xee) { bad_cap++; break; }
        if (n > cap) bad_cap++;
        if (n) {
            comp_ok++;
            int r = n31_lz4_decompress_4k(dst, n, out);
            if (r != 4096 || memcmp(src, out, 4096)) bad_rt++;
            int r2 = LZ4_decompress_safe((const char *)dst, (char *)ref, (int)n, 4096);
            if (r2 != 4096 || memcmp(src, ref, 4096)) bad_std++;
            /* D: corrupt a copy and decode; must not crash (ASan watches) */
            uint8_t *bad = malloc(n);
            memcpy(bad, dst, n);
            bad[rnd() % n] ^= (uint8_t)(1u << (rnd() % 8));
            uint32_t tl = (rnd() & 3) ? n : (uint32_t)(rnd() % n);   /* sometimes truncate */
            if (n31_lz4_decompress_4k(bad, tl, out) != 4096) rej++;
            free(bad);
        }
        free(dst);
    }
    printf("iters=%ld compressed=%u cap_overrun=%u roundtrip_fail=%u not_std_lz4=%u corrupted_rejected=%u\n",
           iters, comp_ok, bad_cap, bad_rt, bad_std, rej);
    return (bad_cap || bad_rt || bad_std) ? 1 : 0;
}
