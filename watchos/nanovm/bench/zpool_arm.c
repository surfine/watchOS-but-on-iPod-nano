/* zpool_arm.c -- instruction cost of nvm_zpool operations on ARM1176
 * (QEMU versatilepb, -icount shift=0: 1 insn = 1 ns, read via SYS_24MHZ).
 * Sizes: uniform 200..3200 B (the bulk of the watchOS __DATA distribution). */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../src/nvm_zpool.h"
#define SYS_24MHZ (*(volatile uint32_t *)0x1000005Cu)
#define NPOOL 6144
static uint8_t pool[NPOOL][4096] __attribute__((aligned(4096)));
static void *fl[NPOOL]; static int nfl;
static void *grab(void *c) { (void)c; return nfl ? fl[--nfl] : 0; }
static void rel(void *c, void *p) { (void)c; fl[nfl++] = p; }
static uint32_t rs = 12345; static uint32_t rnd(void) { rs = rs * 1103515245u + 12345u; return rs >> 8; }
static uint8_t buf[4096], out[4096]; static int32_t live[8192]; static int nl;
int main(void)
{
    for (int i = 0; i < NPOOL; i++) fl[nfl++] = pool[i];
    struct nvm_page_ops po = { grab, rel, 0 }; static struct nvm_zpool z;
    nvm_zpool_init(&z, &po, NPOOL);
    for (int i = 0; i < 4096; i++) buf[i] = (uint8_t)(i * 7);
    uint64_t ts = 0, tl = 0, tf = 0, tc = 0, ns = 0, nld = 0, nf = 0, moved0;
    for (int op = 0; op < 40000; op++) {
        if (nl < 3000 || (nl < 6000 && (rnd() & 1))) {
            uint32_t len = 200 + rnd() % 3000;
            uint32_t a = SYS_24MHZ; int32_t s = nvm_zpool_store(&z, buf, len, NVM_C_LZ4, 0); uint32_t b = SYS_24MHZ;
            if (s < 0) { printf("ENOSPC\n"); break; }
            ts += b - a; ns++; live[nl++] = s;
        } else {
            int j = (int)(rnd() % (uint32_t)nl); enum nvm_codec c; uint32_t sv;
            uint32_t a = SYS_24MHZ; nvm_zpool_load(&z, (uint32_t)live[j], out, &c, &sv); uint32_t b = SYS_24MHZ;
            nvm_zpool_free(&z, (uint32_t)live[j]); uint32_t d = SYS_24MHZ;
            tl += b - a; tf += d - b; nld++; nf++; live[j] = live[--nl];
        }
        if ((op & 15) == 0) { uint32_t a = SYS_24MHZ; nvm_zpool_compact(&z, 80, 32768); tc += SYS_24MHZ - a; }
    }
    moved0 = z.st.moved_bytes;
    /* insns = ticks * 1000 / 24 */
    printf("ops=40000 store=%u insn/op load=%u insn/op free=%u insn/op compact=%u insn per 16 ops (moved %u B total, %u insn/KiB moved)\n",
           (unsigned)(ts * 1000 / 24 / ns), (unsigned)(tl * 1000 / 24 / nld), (unsigned)(tf * 1000 / 24 / nf),
           (unsigned)(tc * 1000 / 24 / (40000 / 16)), (unsigned)moved0, (unsigned)(moved0 ? tc * 1000 / 24 / (moved0 / 1024) : 0));
    printf("pool=%u meta=%u live=%d payload=%u\n", z.st.pool_pages, z.st.meta_pages, nl, z.st.payload_bytes);
    return 0;
}
