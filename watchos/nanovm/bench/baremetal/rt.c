/* Minimal freestanding runtime for QEMU versatilepb + ARM semihosting. */
#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>
#include "include/string.h"
#include "include/stdlib.h"
#include "include/stdio.h"

#ifdef BM_DEVICE
/* Real device (nano 6, WO-DEV-1): no debugger, so the few semihosting calls
 * used here are emulated. Text output goes to a RAM buffer the loader reads
 * back: u32 magic 'NVMO', u32 length, then the bytes. argv is BM_ARGS. */
#ifndef BM_OUTBUF
#define BM_OUTBUF 0x0A800000u
#endif
#ifndef BM_ARGS
#define BM_ARGS "pb mem:0x0A000000:1048576 dev 256"
#endif
static int semi(int op, void *arg)
{
    volatile uint32_t *hdr = (volatile uint32_t *)BM_OUTBUF;
    char *out = (char *)(BM_OUTBUF + 8u);
    if (hdr[0] != 0x4F4D564Eu) { hdr[0] = 0x4F4D564Eu; hdr[1] = 0; }
    switch (op) {
    case 0x04: { const char *t = arg; while (*t && hdr[1] < 0x100000u) out[hdr[1]++] = *t++; return 0; }
    case 0x15: { uint32_t *a = arg; const char *t = BM_ARGS; char *d = (char *)a[0];
                 uint32_t n = 0; while (t[n] && n + 1 < a[1]) { d[n] = t[n]; n++; } d[n] = 0; return 0; }
    case 0x18: { const char *t = "\n#EXIT\n"; while (*t) out[hdr[1]++] = *t++;
                 for (;;) __asm__ volatile("mcr p15,0,%0,c7,c0,4" :: "r"(0)); }   /* wait for interrupt */
    default: return -1;
    }
}
#else
static int semi(int op, void *arg)
{
    register int r0 __asm__("r0") = op;
    register void *r1 __asm__("r1") = arg;
    __asm__ volatile("svc 0x123456" : "+r"(r0) : "r"(r1) : "memory");
    return r0;
}
#endif
void *memcpy(void *d, const void *s, size_t n) { uint8_t *a = d; const uint8_t *b = s;
    if (!(((uintptr_t)a | (uintptr_t)b | n) & 3)) { uint32_t *x = d; const uint32_t *y = s; for (n >>= 2; n; n--) *x++ = *y++; return d; }
    while (n--) *a++ = *b++; return d; }
void *memmove(void *d, const void *s, size_t n) { uint8_t *a = d; const uint8_t *b = s;
    if (a < b) while (n--) *a++ = *b++; else { a += n; b += n; while (n--) *--a = *--b; } return d; }
void *memset(void *d, int c, size_t n) { uint8_t *a = d;
    if (!(((uintptr_t)a | n) & 3)) { uint32_t v = (uint8_t)c * 0x01010101u, *w = d;
        for (n >>= 2; n >= 4; n -= 4) { w[0] = v; w[1] = v; w[2] = v; w[3] = v; w += 4; } while (n--) *w++ = v; return d; }
    while (n--) *a++ = (uint8_t)c; return d; }
int memcmp(const void *x, const void *y, size_t n) { const uint8_t *a = x, *b = y;
    for (; n; n--, a++, b++) if (*a != *b) return *a - *b; return 0; }
size_t strlen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }

extern char __heap_start[];
static char *brk_p = __heap_start;
void *malloc(size_t n) { n = (n + 7) & ~7u; void *p = brk_p; brk_p += n; return p; }
void *calloc(size_t a, size_t b) { void *p = malloc(a * b); memset(p, 0, a * b); return p; }
void free(void *p) { (void)p; }
void qsort(void *base, size_t n, size_t sz, int (*cmp)(const void *, const void *))
{   /* shell sort, only used on small arrays of u32 */
    uint8_t tmp[16]; uint8_t *b = base;
    for (size_t gap = n / 2; gap; gap /= 2)
        for (size_t i = gap; i < n; i++) {
            memcpy(tmp, b + i * sz, sz); size_t j = i;
            while (j >= gap && cmp(b + (j - gap) * sz, tmp) > 0) { memcpy(b + j * sz, b + (j - gap) * sz, sz); j -= gap; }
            memcpy(b + j * sz, tmp, sz);
        }
}
unsigned long strtoul(const char *s, char **e, int base)
{
    unsigned long v = 0; (void)base;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) { s += 2;
        for (;; s++) { int c = *s, d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; if (d < 0) break; v = v * 16 + d; }
    } else for (; *s >= '0' && *s <= '9'; s++) v = v * 10 + (*s - '0');
    if (e) *e = (char *)s; return v;
}
void exit(int c) { (void)c; semi(0x18, (void *)0x20026); for (;;); }
void abort(void) { exit(1); }

static FILE fo = {0, 0, 1}, fe = {0, 0, 1};
FILE *stdout = &fo, *stderr = &fe;
static FILE files[4];
/* "mem:<addr>:<bytes>" opens a blob that QEMU -device loader put in guest RAM
 * (QEMU 11.1 semihosting SYS_OPEN returned EMFILE for existing files here). */
static const uint8_t *mem_base; static long mem_len;
FILE *fopen(const char *p, const char *m)
{
    if (p[0] == 'm' && p[1] == 'e' && p[2] == 'm' && p[3] == ':') {
        char *e; mem_base = (const uint8_t *)strtoul(p + 4, &e, 0); mem_len = (long)strtoul(e + 1, NULL, 0);
        files[3].h = -2; files[3].pos = 0; files[3].out = 0; return &files[3];
    }
    uint32_t a[3] = { (uint32_t)p, (m[0] == 0x77) ? 4u : 0u, strlen(p) };
    int h = semi(0x01, a);
    if (h < 0) { uint32_t e = (uint32_t)semi(0x13, 0); printf("SYS_OPEN(%s) -> %d errno=%u\n", p, h, e); return NULL; }
    for (int i = 0; i < 4; i++) if (!files[i].h) { files[i].h = h; files[i].pos = 0; files[i].out = 0; return &files[i]; }
    return NULL;
}
int fclose(FILE *f) { if (f->h == -2) { f->h = 0; return 0; } uint32_t a[1] = { (uint32_t)f->h }; semi(0x02, a); f->h = 0; return 0; }
size_t fread(void *buf, size_t sz, size_t n, FILE *f)
{
    if (f->h == -2) { size_t want = sz * n; if ((long)want > mem_len - f->pos) want = (size_t)(mem_len - f->pos);
        memcpy(buf, mem_base + f->pos, want); f->pos += (long)want; return want / sz; }
    uint32_t a[3] = { (uint32_t)f->h, (uint32_t)buf, sz * n };
    int left = semi(0x06, a);
    size_t got = sz * n - (size_t)left; f->pos += (long)got; return got / sz;
}
int fseek(FILE *f, long off, int wh)
{
    if (f->h == -2) { f->pos = (wh == SEEK_END) ? mem_len + off : off; return 0; }
    if (wh == SEEK_END) { uint32_t a[1] = { (uint32_t)f->h }; off += semi(0x0C, a); }
    uint32_t a[2] = { (uint32_t)f->h, (uint32_t)off }; semi(0x0A, a); f->pos = off; return 0;
}
long ftell(FILE *f) { return f->pos; }

static char obuf[512]; static int on;
static void flush(FILE *f)
{
    obuf[on] = 0;
    if (f->out) semi(0x04, obuf);
    else { uint32_t a[3] = { (uint32_t)f->h, (uint32_t)obuf, (uint32_t)on }; semi(0x05, a); }
    on = 0;
}
static void put(FILE *f, char c) { obuf[on++] = c; if (on == 511 || c == '\n') flush(f); }
static void pad(FILE *f, const char *s, int len, int w, int left)
{ if (!left) for (int i = len; i < w; i++) put(f, ' '); for (int i = 0; i < len; i++) put(f, s[i]); if (left) for (int i = len; i < w; i++) put(f, ' '); }
static int vfmt(FILE *f, const char *fmt, va_list ap)
{
    char t[40];
    for (; *fmt; fmt++) {
        if (*fmt != '%') { put(f, *fmt); continue; }
        fmt++; int left = 0, w = 0, prec = -1, lng = 0;
        if (*fmt == '-') { left = 1; fmt++; }
        while (*fmt >= '0' && *fmt <= '9') w = w * 10 + (*fmt++ - '0');
        if (*fmt == '.') { fmt++; prec = 0; while (*fmt >= '0' && *fmt <= '9') prec = prec * 10 + (*fmt++ - '0'); }
        while (*fmt == 'l' || *fmt == 'z') { lng++; fmt++; }
        int n = 0;
        switch (*fmt) {
        case 's': { const char *s = va_arg(ap, const char *); pad(f, s, (int)strlen(s), w, left); break; }
        case 'c': t[0] = (char)va_arg(ap, int); pad(f, t, 1, w, left); break;
        case 'd': case 'u': case 'x': {
            unsigned long long v; int neg = 0;
            if (lng >= 2) v = va_arg(ap, unsigned long long);
            else if (*fmt == 'd') { long x = va_arg(ap, long); if (x < 0) { neg = 1; v = (unsigned long long)(-x); } else v = (unsigned long long)x; }
            else v = va_arg(ap, unsigned long);
            unsigned base = *fmt == 'x' ? 16 : 10; char r[24]; int k = 0;
            do { unsigned d = (unsigned)(v % base); r[k++] = (char)(d < 10 ? '0' + d : 'a' + d - 10); v /= base; } while (v);
            if (neg) t[n++] = '-'; while (k) t[n++] = r[--k]; pad(f, t, n, w, left); break; }
        case 'f': {
            double v = va_arg(ap, double); if (prec < 0) prec = 6; if (v < 0) { t[n++] = '-'; v = -v; }
            unsigned long long sc = 1; for (int i = 0; i < prec; i++) sc *= 10;
            unsigned long long iv = (unsigned long long)(v * (double)sc + 0.5), ip = iv / sc, fp = iv % sc;
            char r[24]; int k = 0; do { r[k++] = (char)('0' + ip % 10); ip /= 10; } while (ip); while (k) t[n++] = r[--k];
            if (prec) { t[n++] = '.'; for (int i = prec - 1; i >= 0; i--) { unsigned long long p10 = 1; for (int j = 0; j < i; j++) p10 *= 10; t[n++] = (char)('0' + (fp / p10) % 10); } }
            pad(f, t, n, w, left); break; }
        case '%': put(f, '%'); break;
        default: put(f, '?');
        }
    }
    return 0;
}
int printf(const char *fmt, ...) { va_list ap; va_start(ap, fmt); vfmt(stdout, fmt, ap); va_end(ap); return 0; }
int fprintf(FILE *f, const char *fmt, ...) { va_list ap; va_start(ap, fmt); vfmt(f, fmt, ap); va_end(ap); if (!f->out) flush(f); return 0; }
void perror(const char *s) { printf("error: %s\n", s); }

/* argv via semihosting SYS_GET_CMDLINE (0x15) */
extern int main(int, char **);
static char cmdline[512]; static char *av[8];
/* 1:1 section map, RAM normal write-back cacheable, peripherals strongly
 * ordered. With the MMU off every access is strongly ordered and unaligned
 * loads fault (ARMv6 and QEMU agree), unlike the kernel, which runs with
 * the MMU on and SCTLR.U=1. */
static uint32_t l1[4096] __attribute__((aligned(16384)));
static void mmu_on(void)
{
    for (uint32_t i = 0; i < 4096; i++) {
        uint32_t base = i << 20, attr = (3u << 10) | 2u;            /* AP=RW, section */
        if (base < 0x10000000u) attr |= (1u << 3) | (1u << 2);       /* C|B: write-back */
        l1[i] = base | attr;
    }
    uint32_t z = 0, dacr = 0xffffffffu, sctlr;
    __asm__ volatile("mcr p15,0,%0,c7,c7,0" :: "r"(z));             /* inv I+D caches */
    __asm__ volatile("mcr p15,0,%0,c8,c7,0" :: "r"(z));             /* inv TLB */
    __asm__ volatile("mcr p15,0,%0,c2,c0,2" :: "r"(z));             /* TTBCR=0 */
    __asm__ volatile("mcr p15,0,%0,c2,c0,0" :: "r"((uint32_t)l1));  /* TTBR0 */
    __asm__ volatile("mcr p15,0,%0,c3,c0,0" :: "r"(dacr));          /* all managers */
    __asm__ volatile("mrc p15,0,%0,c1,c0,0" : "=r"(sctlr));
    sctlr |= 1u | (1u << 2) | (1u << 12) | (1u << 22);              /* M C I U */
    sctlr &= ~2u;                                                     /* A=0 */
    __asm__ volatile("mcr p15,0,%0,c1,c0,0" :: "r"(sctlr) : "memory");
}
#ifdef BM_PMU
#include "pmu1176.h"
#endif
void bm_main(void)
{
    mmu_on();
#ifdef BM_PMU
    pmu_start();
#endif
    uint32_t a[2] = { (uint32_t)cmdline, sizeof(cmdline) };
    semi(0x15, a);
    int ac = 0; char *p = cmdline;
    while (*p && ac < 8) { while (*p == ' ') *p++ = 0; if (!*p) break;
        if (*p == '"') { av[ac++] = ++p; while (*p && *p != '"') p++; if (*p) *p++ = 0; }
        else { av[ac++] = p; while (*p && *p != ' ') p++; } }
    exit(main(ac, av));
}
