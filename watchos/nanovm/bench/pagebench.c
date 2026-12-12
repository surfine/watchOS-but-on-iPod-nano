/*
 * pagebench.c -- compress every 4 KiB page of a corpus file with several
 * page compressors, verify the round trip, and report sizes and time.
 *
 * Builds for the Mac host (clock_gettime) and for ARM1176 bare metal on
 * QEMU versatilepb with semihosting (time = instruction count under
 * -icount shift=0, read from the 24 MHz system counter).
 *
 * usage: pagebench <pages-file> <label> [max-pages] [csv-out]
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../third_party/lz4/lz4.h"
#include "../third_party/minilzo/minilzo.h"
#include "../third_party/wkdm/WKdm.h"

/* n31 compressor, extracted verbatim from the nano 7 kernel tree */
#include "../src/n31lz4_extract.c"

#define PG 4096u

/* ---------------- timing ---------------- */
#if defined(__arm__) && !defined(__APPLE__) && defined(BM_PMU)
/* real ARM1176 (nano 6): core cycles from the CP15 c15 cycle counter */
#include "baremetal/pmu1176.h"
static inline uint64_t now_units(void) { return pmu_cycles64(); }
static const char *UNIT = "cycles";
static double units_to_report(uint64_t t) { return (double)t; }
#elif defined(__arm__) && !defined(__APPLE__)
/* versatilepb SYS_24MHZ counter. With -icount shift=0 one guest instruction
 * advances virtual time by 1 ns, so ticks*1000/24 = instructions. */
#define SYS_24MHZ (*(volatile uint32_t *)0x1000005Cu)
static inline uint64_t now_units(void) { return SYS_24MHZ; }
static const char *UNIT = "insn";
static double units_to_report(uint64_t t) { return (double)t * 1000.0 / 24.0; }
#else
#include <time.h>
static inline uint64_t now_units(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC_RAW, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}
static const char *UNIT = "ns";
static double units_to_report(uint64_t t) { return (double)t; }
#endif

/* ---------------- codecs ---------------- */
typedef uint32_t (*comp_fn)(const uint8_t *src, uint8_t *dst, uint32_t cap);
typedef int (*decomp_fn)(const uint8_t *src, uint32_t len, uint8_t *dst);

static uint32_t c_n31(const uint8_t *s, uint8_t *d, uint32_t cap)
{
    (void)cap;
    return n31_lz4_compress_4k(s, d, 2046u); /* same cap as the kernel */
}
static int d_n31(const uint8_t *s, uint32_t n, uint8_t *d) { return n31_lz4_decompress_4k(s, n, d); }

static uint32_t c_lz4(const uint8_t *s, uint8_t *d, uint32_t cap)
{
    int r = LZ4_compress_default((const char *)s, (char *)d, PG, (int)cap);
    return r > 0 ? (uint32_t)r : 0u;
}
static uint32_t c_lz4a4(const uint8_t *s, uint8_t *d, uint32_t cap)
{
    int r = LZ4_compress_fast((const char *)s, (char *)d, PG, (int)cap, 4);
    return r > 0 ? (uint32_t)r : 0u;
}
static int d_lz4(const uint8_t *s, uint32_t n, uint8_t *d)
{
    return LZ4_decompress_safe((const char *)s, (char *)d, (int)n, PG);
}

static uint8_t lzo_wrk[LZO1X_1_MEM_COMPRESS] __attribute__((aligned(8)));
static uint32_t c_lzo(const uint8_t *s, uint8_t *d, uint32_t cap)
{
    lzo_uint out = 0;
    (void)cap;
    if (lzo1x_1_compress(s, PG, d, &out, lzo_wrk) != LZO_E_OK) return 0;
    return (uint32_t)out;
}
static int d_lzo(const uint8_t *s, uint32_t n, uint8_t *d)
{
    lzo_uint out = PG;
    if (lzo1x_decompress_safe(s, n, d, &out, NULL) != LZO_E_OK) return -1;
    return (int)out;
}

static uint32_t c_wkdm(const uint8_t *s, uint8_t *d, uint32_t cap)
{
    (void)cap;
    return WKdm_compress((WK_word *)(uintptr_t)s, (WK_word *)(uintptr_t)d, PG / 4u);
}
static int d_wkdm(const uint8_t *s, uint32_t n, uint8_t *d)
{
    (void)n;
    WKdm_decompress((WK_word *)(uintptr_t)s, (WK_word *)(uintptr_t)d, PG / 4u);
    return PG;
}

struct codec { const char *name; comp_fn c; decomp_fn d; };
static const struct codec CODECS[] = {
    { "n31lz4", c_n31, d_n31 },
    { "lz4",    c_lz4, d_lz4 },
    { "lz4a4",  c_lz4a4, d_lz4 },
    { "lzo1x1", c_lzo, d_lzo },
    { "wkdm",   c_wkdm, d_wkdm },
};
#define NCODEC (sizeof(CODECS) / sizeof(CODECS[0]))

/* ---------------- helpers ---------------- */
static int page_same_fill(const uint8_t *p, uint32_t *val)
{
    const uint32_t *w = (const uint32_t *)(const void *)p;
    uint32_t v = w[0];
    for (uint32_t i = 1; i < PG / 4u; i++)
        if (w[i] != v) return 0;
    *val = v;
    return 1;
}

static int cmp_u32(const void *a, const void *b)
{
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return x < y ? -1 : x > y;
}

static uint8_t src[PG] __attribute__((aligned(16)));
static uint8_t cbuf[8192] __attribute__((aligned(16)));
static uint8_t dbuf[PG + 64] __attribute__((aligned(16)));

int main(int argc, char **argv)
{
    if (argc < 3) {
        fprintf(stderr, "usage: %s pages-file label [max-pages] [csv-out]\n", argv[0]);
        return 2;
    }
    uint32_t maxp = argc > 3 ? (uint32_t)strtoul(argv[3], NULL, 0) : 0xffffffffu;
    FILE *f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); return 1; }
    FILE *csv = argc > 4 ? fopen(argv[4], "w") : NULL;
#ifdef BM_TRACE
    printf("trace: start\n");
#endif
    if (lzo_init() != LZO_E_OK) { fprintf(stderr, "lzo_init failed\n"); return 1; }

    /* count pages */
    fseek(f, 0, SEEK_END);
    long fsz = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint32_t npages = (uint32_t)(fsz / (long)PG);
    if (npages > maxp) npages = maxp;

    uint32_t *sizes[NCODEC];
    for (unsigned k = 0; k < NCODEC; k++) sizes[k] = calloc(npages, sizeof(uint32_t));
    uint64_t tc[NCODEC] = {0}, td[NCODEC] = {0};
    uint32_t fails[NCODEC] = {0};
    uint32_t nzero = 0, nsame = 0;

    if (csv) {
        fprintf(csv, "page,same");
        for (unsigned k = 0; k < NCODEC; k++) fprintf(csv, ",%s", CODECS[k].name);
        fprintf(csv, "\n");
    }

    for (uint32_t i = 0; i < npages; i++) {
        if (fread(src, 1, PG, f) != PG) { npages = i; break; }
        uint32_t v;
        int same = page_same_fill(src, &v);
        if (same) { if (v == 0) nzero++; else nsame++; }
        for (unsigned k = 0; k < NCODEC; k++) {
#ifdef BM_TRACE
            printf("trace: page %u codec %s\n", i, CODECS[k].name);
#endif
            uint64_t t0 = now_units();
            uint32_t n = CODECS[k].c(src, cbuf, sizeof(cbuf));
            uint64_t t1 = now_units();
            tc[k] += t1 - t0;
            if (n == 0) { sizes[k][i] = PG; continue; } /* incompressible: stored raw */
            if (n > PG) { sizes[k][i] = PG; }            /* expanded: would be stored raw */
            else sizes[k][i] = n;
            memset(dbuf, 0xa5, sizeof(dbuf));
            t0 = now_units();
            int r = CODECS[k].d(cbuf, n, dbuf);
            t1 = now_units();
            td[k] += t1 - t0;
            if (r != (int)PG || memcmp(src, dbuf, PG) != 0) fails[k]++;
        }
        if (csv) {
            fprintf(csv, "%u,%d", i, same ? (v == 0 ? 1 : 2) : 0);
            for (unsigned k = 0; k < NCODEC; k++) fprintf(csv, ",%u", sizes[k][i]);
            fprintf(csv, "\n");
        }
    }
    fclose(f);
    if (csv) fclose(csv);

    printf("# corpus=%s pages=%u zero=%u samefill=%u unit=%s\n", argv[2], npages, nzero, nsame, UNIT);
    printf("%-8s %-7s %7s %7s %6s %6s %6s %7s %7s %10s %10s %5s\n",
           "label", "codec", "ratio", "ratioSF", "p50", "p90", "raw%", "<=2046%", "<=3072%",
           "comp/pg", "decomp/pg", "fail");
    for (unsigned k = 0; k < NCODEC; k++) {
        uint64_t tot = 0, totsf = 0;
        uint32_t fit2k = 0, fit3k = 0, raw = 0;
        uint32_t *tmp = malloc(npages * sizeof(uint32_t));
        for (uint32_t i = 0; i < npages; i++) {
            uint32_t s = sizes[k][i];
            tot += s;
            tmp[i] = s;
            if (s >= PG) raw++;
            if (s <= 2046u) fit2k++;
            if (s <= 3072u) fit3k++;
        }
        /* ratio with same-fill pages stored in 0 bytes (needs a re-read of flags;
         * approximate: subtract their compressed size) */
        totsf = tot;
        qsort(tmp, npages, sizeof(uint32_t), cmp_u32);
        double r = tot ? (double)npages * PG / (double)tot : 0;
        (void)totsf;
        printf("%-8s %-7s %7.3f %7s %6u %6u %6.1f %7.1f %7.1f %10.0f %10.0f %5u\n",
               argv[2], CODECS[k].name, r, "-", tmp[npages / 2], tmp[npages * 9 / 10],
               100.0 * raw / npages, 100.0 * fit2k / npages, 100.0 * fit3k / npages,
               units_to_report(tc[k]) / npages, units_to_report(td[k]) / (npages ? npages : 1),
               fails[k]);
        free(tmp);
    }
    return 0;
}
