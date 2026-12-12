/*
 * zpool_sim.c -- (1) correctness test of src/nvm_zpool.c against a shadow
 * copy, (2) same-trace comparison of pool footprint: n31_zpager size classes
 * vs nvm_zpool with and without compaction.
 *
 * The trace: object sizes come from a pagebench CSV column (real watchOS
 * pages); ops are a random walk around a live-set target with an optional
 * phase that drops half of the live set (an app exiting), then refills.
 *
 * usage: zpool_sim <sizes.csv> <column> [live-target] [ops] [seed]
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/nvm_zpool.h"

/* ---------- page provider (host) ---------- */
static uint32_t g_pages_out;
static void *grab(void *ctx) { (void)ctx; void *p = aligned_alloc(4096, 4096); if (p) g_pages_out++; return p; }
static void release(void *ctx, void *p) { (void)ctx; free(p); g_pages_out--; }

/* ---------- size trace ---------- */
static uint32_t *sizes; static uint8_t *same; static uint32_t nsizes;
static void load_csv(const char *path, const char *col)
{
    FILE *f = fopen(path, "r");
    if (!f) { perror(path); exit(1); }
    char line[512]; int ci = -1;
    fgets(line, sizeof line, f);
    { int k = 0; for (char *t = strtok(line, ",\n"); t; t = strtok(NULL, ",\n"), k++) if (!strcmp(t, col)) ci = k; }
    if (ci < 0) { fprintf(stderr, "no column %s\n", col); exit(1); }
    uint32_t cap = 1 << 16; sizes = malloc(cap * 4); same = malloc(cap);
    while (fgets(line, sizeof line, f)) {
        int k = 0; uint32_t v = 0, sf = 0;
        for (char *t = strtok(line, ",\n"); t; t = strtok(NULL, ",\n"), k++) {
            if (k == 1) sf = (uint32_t)atoi(t);
            if (k == ci) v = (uint32_t)atoi(t);
        }
        if (nsizes == cap) { cap *= 2; sizes = realloc(sizes, cap * 4); same = realloc(same, cap); }
        sizes[nsizes] = v; same[nsizes] = (uint8_t)sf; nsizes++;
    }
    fclose(f);
}

static uint64_t rs = 0x9e3779b97f4a7c15ull;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (uint32_t)rs; }

/* ---------- n31 class allocator model ---------- */
static const uint16_t kStride[6] = { 128, 256, 512, 816, 1360, 2048 };
static const uint8_t kCap[6] = { 32, 16, 8, 5, 3, 2 };
struct n31slab { uint8_t cls, used; uint32_t mask; };
static struct n31slab *n31s; static uint32_t n31n, n31cap, n31pages;
static int32_t *n31free; static uint32_t n31nfree;      /* free slab descriptors */
static int32_t n31partial[6][4096]; static uint32_t n31np[6];
static int n31_store(uint32_t len, uint32_t *h)
{
    if (len > 2046) return -1;
    int c = 0; while (len > kStride[c]) c++;
    int32_t si = -1;
    while (n31np[c]) { si = n31partial[c][n31np[c] - 1]; if (n31s[si].mask) break; n31np[c]--; si = -1; }
    if (si < 0) {
        if (n31nfree) si = n31free[--n31nfree];
        else { if (n31n == n31cap) { n31cap = n31cap ? n31cap * 2 : 1024; n31s = realloc(n31s, n31cap * sizeof *n31s); n31free = realloc(n31free, n31cap * 4); } si = (int32_t)n31n++; }
        n31s[si].cls = (uint8_t)c; n31s[si].used = 0; n31s[si].mask = kCap[c] >= 32 ? 0xffffffffu : ((1u << kCap[c]) - 1);
        n31pages++;
        n31partial[c][n31np[c]++] = si;
    }
    uint32_t slot = (uint32_t)__builtin_ctz(n31s[si].mask);
    n31s[si].mask &= ~(1u << slot); n31s[si].used++;
    *h = ((uint32_t)si << 5) | slot;
    return 0;
}
static void n31_free(uint32_t h)
{
    uint32_t si = h >> 5, slot = h & 31;
    struct n31slab *s = &n31s[si];
    int was_full = s->mask == 0;
    s->mask |= 1u << slot; s->used--;
    if (s->used == 0) { n31pages--; n31free[n31nfree++] = (int32_t)si; s->mask = 0; return; }
    if (was_full) n31partial[s->cls][n31np[s->cls]++] = (int32_t)si;
}

/* ---------- run ---------- */
struct live { int32_t zslot, zslot_c; uint32_t n31h; uint32_t idx; uint8_t in_n31, in_z, in_zc; };

int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "usage: %s sizes.csv column [live] [ops] [seed] [compact-bytes-per-16-ops] [pct-live]\n", argv[0]); return 2; }
    load_csv(argv[1], argv[2]);
    uint32_t target = argc > 3 ? (uint32_t)atoi(argv[3]) : 4000;
    uint32_t ops = argc > 4 ? (uint32_t)atoi(argv[4]) : 200000;
    uint32_t cbudget = argc > 6 ? (uint32_t)atoi(argv[6]) : 4096;   /* bytes moved per 16 ops */
    uint32_t cpct = argc > 7 ? (uint32_t)atoi(argv[7]) : 60;
    if (argc > 5) rs ^= (uint64_t)atoll(argv[5]) * 0x2545F4914F6CDD1Dull;

    struct nvm_page_ops po = { grab, release, NULL };
    struct nvm_zpool z, zc;
    nvm_zpool_init(&z, &po, 16384);
    nvm_zpool_init(&zc, &po, 16384);
    struct live *L = calloc(target * 4, sizeof *L); uint32_t nl = 0;
    uint8_t buf[4096], out[4096];
    uint64_t sum_pay = 0, sum_n31 = 0, sum_z = 0, sum_zc = 0, sum_live = 0, samples = 0, rej_n31 = 0, verified = 0, bad = 0;
    uint32_t peak_n31 = 0, peak_z = 0, peak_zc = 0, n31_res = 0;
#define N31RES(e) (!(e)->in_n31 && same[(e)->idx] != 1)

    for (uint32_t op = 0; op < ops; op++) {
        /* phase: every 20000 ops, drop half the live set (app exit) */
        if (op % 20000 == 10000) {
            for (uint32_t k = 0; k < nl / 2; k++) {
                uint32_t j = rnd() % nl;
                struct live *e = &L[j];
                if (e->in_n31) n31_free(e->n31h); else if (N31RES(e)) n31_res--;
                nvm_zpool_free(&z, (uint32_t)e->zslot);
                nvm_zpool_free(&zc, (uint32_t)e->zslot_c);
                L[j] = L[--nl];
            }
        }
        int do_store = nl < target ? (rnd() % 100 < 70) : (rnd() % 100 < 30);
        if (do_store || nl == 0) {
            uint32_t i = rnd() % nsizes, len = sizes[i];
            struct live e; memset(&e, 0, sizeof e); e.idx = i;
            for (uint32_t k = 0; k < 4096; k++) buf[k] = (uint8_t)(i * 131 + k * 7);
            if (same[i]) {
                e.zslot = nvm_zpool_store(&z, NULL, 0, NVM_C_SAME, i);
                e.zslot_c = nvm_zpool_store(&zc, NULL, 0, NVM_C_SAME, i);
                e.in_n31 = (same[i] == 1) ? 0 : (n31_store(29, &e.n31h) == 0); /* n31: zero pages 0 B; other fills via LZ4 ~29 B */
            } else {
                if (len >= 4096 || len > 3264) { rej_n31++; continue; }  /* stays resident in every scheme */
                e.zslot = nvm_zpool_store(&z, buf, len, NVM_C_LZ4, 0);
                e.zslot_c = nvm_zpool_store(&zc, buf, len, NVM_C_LZ4, 0);
                e.in_n31 = n31_store(len, &e.n31h) == 0;
                if (!e.in_n31) rej_n31++;
            }
            if (N31RES(&e)) n31_res++;
            if (e.zslot < 0 || e.zslot_c < 0) { fprintf(stderr, "ENOSPC at op %u\n", op); return 1; }
            L[nl++] = e;
        } else {
            uint32_t j = rnd() % nl;
            struct live *e = &L[j];
            enum nvm_codec c; uint32_t sv;
            int32_t r = nvm_zpool_load(&zc, (uint32_t)e->zslot_c, out, &c, &sv);
            uint32_t i = e->idx;
            if (same[i]) { if (c != NVM_C_SAME || sv != i) bad++; }
            else {
                for (uint32_t k = 0; k < 4096; k++) buf[k] = (uint8_t)(i * 131 + k * 7);
                if (r != (int32_t)sizes[i] || memcmp(out, buf, sizes[i])) bad++;
            }
            verified++;
            if (e->in_n31) n31_free(e->n31h); else if (N31RES(e)) n31_res--;
            nvm_zpool_free(&z, (uint32_t)e->zslot);
            nvm_zpool_free(&zc, (uint32_t)e->zslot_c);
            L[j] = L[--nl];
        }
        if (op % 16 == 0) nvm_zpool_compact(&zc, cpct, cbudget);
        if (op % 100 == 0 && op > 5000) {
            uint32_t pz = z.st.pool_pages + z.st.meta_pages, pzc = zc.st.pool_pages + zc.st.meta_pages;
            sum_n31 += n31pages + n31_res; sum_z += pz; sum_zc += pzc; sum_live += nl; samples++; sum_pay += zc.st.payload_bytes;
            if (n31pages + n31_res > peak_n31) peak_n31 = n31pages + n31_res;
            if (pz > peak_z) peak_z = pz;
            if (pzc > peak_zc) peak_zc = pzc;
        }
    }
    /* teardown check */
    for (uint32_t j = 0; j < nl; j++) { nvm_zpool_free(&z, (uint32_t)L[j].zslot); nvm_zpool_free(&zc, (uint32_t)L[j].zslot_c); }
    uint32_t leftover = z.st.pool_pages + zc.st.pool_pages;
    printf("trace=%s col=%s live_target=%u ops=%u verified_loads=%llu bad=%llu leftover_pool_pages=%u\n",
           argv[1], argv[2], target, ops, (unsigned long long)verified, (unsigned long long)bad, leftover);
    printf("avg live objs=%.0f | avg footprint pages (pool+meta, n31 also counts its rejected pages left resident): n31=%.0f (+79 fixed meta) zpool=%.0f zpool+compact=%.0f | peak n31=%u zpool=%u zpool+compact=%u\n",
           (double)sum_live / samples, (double)sum_n31 / samples, (double)sum_z / samples, (double)sum_zc / samples,
           peak_n31, peak_z, peak_zc);
    printf("avg live payload pages (ideal, no headers)=%.0f | compaction budget %u B/16 ops, threshold %u%% live\n", (double)sum_pay / samples / 4096.0, cbudget, cpct);
    printf("n31 rejected (stay resident) per stored: %.3f | compaction: %u segs freed, %u KiB moved (%.1f B/op)\n",
           (double)rej_n31 / ops, zc.st.compactions, zc.st.moved_bytes / 1024, (double)zc.st.moved_bytes / ops);
    nvm_zpool_destroy(&z); nvm_zpool_destroy(&zc);
    return bad ? 1 : 0;
}
