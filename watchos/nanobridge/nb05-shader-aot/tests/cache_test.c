/* cache_test — the NGSB precompiled path must give exactly what the runtime compiler gives,
 * and must fall back (never fake success) on anything it does not recognise.
 *
 *   cache_test BLOB.bin SHADER.{v,f}.glsl ...
 *
 * Linked with the guest's ngsl.c + ngsl_cache.c (same converter id as the blob).
 *  A. every source: runtime compile (cache disabled) vs ngsl_compile with the blob attached
 *     -> same ok/log/interface, and 200 random invocations bit-identical (all registers, rc)
 *  B. a source not in the blob (one byte changed) -> miss, runtime compile, same result as
 *     compiling it directly (including a failing compile staying a failure)
 *  C. corrupt one byte inside a record -> bad_records++, falls back to the runtime compiler
 *  D. wrong converter id / truncated blob / wrong ABI tag -> blob rejected, nothing loaded
 *  E. timing and heap: runtime compile vs load, per shader (host numbers) */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <malloc/malloc.h>
#include "ngsl.h"
#include "ngsl_cache.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)

static char *slurp(const char *p, size_t *n) {
    FILE *f = fopen(p, "rb"); if (!f) return NULL;
    fseek(f, 0, SEEK_END); long m = ftell(f); fseek(f, 0, SEEK_SET);
    char *b = (char *)malloc((size_t)m + 1); size_t r = fread(b, 1, (size_t)m, f); b[r] = 0; fclose(f); if (n) *n = r; return b;
}
static double now_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e6 + t.tv_nsec / 1e3; }
static uint32_t rng = 4242;
static float rnd(void) { rng = rng * 1664525u + 1013904223u; return ((float)(rng >> 8) / 16777216.f) * 4.f - 2.f; }
static void sample(void *u, int unit, int kind, const float *c, float bias, float lod, float out[4]) {
    (void)u; float b = isnan(bias) ? 0.f : bias;
    out[0] = fmodf(fabsf(c[0] * 3.1f + unit), 1.f); out[1] = fmodf(fabsf(c[1] * 2.3f + (kind ? c[2] : 0)), 1.f);
    out[2] = fmodf(fabsf(c[0] * c[1] + b + lod), 1.f); out[3] = 0.5f;
}
static int same_iface(const ngsl_var *a, const ngsl_var *b, int n) {
    for (int i = 0; i < n; i++) if (strcmp(a[i].name, b[i].name) || a[i].gltype != b[i].gltype || a[i].count != b[i].count ||
        a[i].off != b[i].off || a[i].esize != b[i].esize || a[i].used != b[i].used || a[i].loc != b[i].loc) return 0;
    return 1;
}
static const char *equal(const ngsl_shader *a, const ngsl_shader *b, int trials) {
    if (a->ok != b->ok || strcmp(a->log, b->log)) return "ok/log";
    if (!a->ok) return NULL;
    if (a->nregs != b->nregs || a->nattribs != b->nattribs || a->nuniforms != b->nuniforms || a->nvaryings != b->nvaryings) return "sizes";
    if (!same_iface(a->attribs, b->attribs, a->nattribs) || !same_iface(a->uniforms, b->uniforms, a->nuniforms) || !same_iface(a->varyings, b->varyings, a->nvaryings)) return "interface";
    if (a->fragcolor_off != b->fragcolor_off || a->pos_off != b->pos_off || a->fragcoord_off != b->fragcoord_off || a->uses_discard != b->uses_discard) return "builtins";
    ngsl_env env = { 0, sample };
    float *A = malloc(4 * (size_t)a->nregs), *B = malloc(4 * (size_t)a->nregs);
    const char *why = NULL;
    for (int t = 0; t < trials && !why; t++) {
        memcpy(A, a->init, 4 * (size_t)a->nregs);
        const ngsl_var *L[3] = { a->attribs, a->uniforms, a->varyings }; int N[3] = { a->nattribs, a->nuniforms, a->nvaryings };
        for (int j = 0; j < 3; j++) for (int i = 0; i < N[j]; i++) for (int k = 0; k < L[j][i].count * L[j][i].esize; k++) A[L[j][i].off + k] = rnd();
        if (a->fragcoord_off >= 0) for (int k = 0; k < 4; k++) A[a->fragcoord_off + k] = rnd() * 100.f;
        memcpy(B, A, 4 * (size_t)a->nregs);
        if (memcmp(a->init, b->init, 4 * (size_t)a->nregs)) why = "init";
        int r1 = ngsl_exec(a, A, &env), r2 = ngsl_exec(b, B, &env);
        if (r1 != r2 || memcmp(A, B, 4 * (size_t)a->nregs)) why = "execution";
    }
    free(A); free(B); return why;
}
static size_t heap(void) { malloc_statistics_t s; malloc_zone_statistics(NULL, &s); return s.size_in_use; }

int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "usage: %s BLOB.bin SHADER... \n", argv[0]); return 2; }
    size_t blen; unsigned char *blob = (unsigned char *)slurp(argv[1], &blen);
    CHECK(blob && ngsl_cache_attach(blob, blen) == 0, "blob not attached (reason %u)", ngsl_cache_get_stats().reject_reason);
    int n = 0, hits = 0, inv = 0;
    double t_comp = 0, t_load = 0; long h_comp = 0, h_load = 0;
    for (int i = 2; i < argc; i++) {
        const char *p = argv[i];
        int stage = strstr(p, ".f.") ? NGSL_FRAGMENT : NGSL_VERTEX;
        char *src = slurp(p, NULL); if (!src) continue;
        n++;
        ngsl_cache_disable = 1;
        size_t h0 = heap(); double t0 = now_us();
        ngsl_shader *c = ngsl_compile(stage, src);
        double t1 = now_us(); size_t h1 = heap();
        ngsl_cache_disable = 0;
        unsigned hb = ngsl_cache_get_stats().hits;
        size_t h2 = heap(); double t2 = now_us();
        ngsl_shader *l = ngsl_compile(stage, src);
        double t3 = now_us(); size_t h3 = heap();
        int hit = ngsl_cache_get_stats().hits > hb;
        if (c->ok) {
            CHECK(hit && l->borrowed, "%s: compiles at run time but was not served from the blob", p);
            if (hit) { hits++; t_comp += t1 - t0; t_load += t3 - t2; h_comp += (long)(h1 - h0); h_load += (long)(h3 - h2); }
        } else CHECK(!hit && !l->ok, "%s: failing source must stay a runtime compile failure", p);
        const char *why = equal(c, l, 200); inv += c->ok ? 200 : 0;
        CHECK(!why, "%s: precompiled differs from runtime compile (%s)", p, why);
        /* B: one byte changed -> not in the blob -> runtime compile, identical to direct compile */
        if (c->ok) {
            size_t L = strlen(src); char *m = malloc(L + 3); memcpy(m, src, L); memcpy(m + L, "\n ", 3);
            unsigned mb = ngsl_cache_get_stats().misses;
            ngsl_shader *x = ngsl_compile(stage, m);
            CHECK(ngsl_cache_get_stats().misses == mb + 1 && !x->borrowed, "%s: modified source must miss", p);
            ngsl_cache_disable = 1; ngsl_shader *y = ngsl_compile(stage, m); ngsl_cache_disable = 0;
            const char *w2 = equal(y, x, 20); CHECK(!w2, "%s: miss path differs from direct compile (%s)", p, w2);
            ngsl_free(x); ngsl_free(y); free(m);
        }
        ngsl_free(c); ngsl_free(l); free(src);
    }
    /* C: corrupt a record byte -> rejected record, runtime compile */
    {
        const char *p = argv[2]; int stage = strstr(p, ".f.") ? NGSL_FRAGMENT : NGSL_VERTEX; char *src = slurp(p, NULL);
        unsigned char *bad = malloc(blen); memcpy(bad, blob, blen);
        uint32_t eoff = bad[16] | bad[17] << 8, ne = bad[12] | bad[13] << 8;
        for (uint32_t k = 0; k < ne; k++) { uint32_t off = bad[eoff + 48*k + 32] | bad[eoff + 48*k + 33] << 8 | bad[eoff + 48*k + 34] << 16; bad[off + 100] ^= 0x40; }
        CHECK(ngsl_cache_attach(bad, blen) == 0, "corrupt-record blob should still attach (header intact)");
        unsigned br = ngsl_cache_get_stats().bad_records;
        ngsl_shader *s = ngsl_compile(stage, src);
        CHECK(ngsl_cache_get_stats().bad_records == br + 1 && !s->borrowed && s->ok, "corrupt record must fall back to the runtime compiler");
        ngsl_free(s);
        /* D: header-level rejections */
        memcpy(bad, blob, blen); bad[24] ^= 1;   /* converter id */
        CHECK(ngsl_cache_attach(bad, blen) == 3, "wrong converter id must be rejected");
        s = ngsl_compile(stage, src); CHECK(!s->borrowed && s->ok, "rejected blob must not be used"); ngsl_free(s);
        memcpy(bad, blob, blen); bad[20] ^= 1;   /* ABI tag */
        CHECK(ngsl_cache_attach(bad, blen) == 2, "wrong ABI tag must be rejected");
        CHECK(ngsl_cache_attach(blob, blen - 16) == 5, "truncated blob must be rejected");
        memcpy(bad, blob, blen); bad[60] ^= 1;   /* firmware string: header crc */
        CHECK(ngsl_cache_attach(bad, blen) == 4, "edited header must fail its checksum");
        free(bad); free(src);
    }
    printf("%s cache_test: %d sources, %d served from the blob, %d invocations compared, %d failures\n", fails ? "FAIL" : "PASS", n, hits, inv, fails);
    printf("host: runtime compile %.0f us total (%.1f us/shader), blob load %.0f us total (%.2f us/shader) -> %.0fx\n",
           t_comp, t_comp / (hits ? hits : 1), t_load, t_load / (hits ? hits : 1), t_load > 0 ? t_comp / t_load : 0);
    printf("host heap kept per shader: compiled %ld B, loaded %ld B (arrays borrowed from the blob)\n", h_comp / (hits ? hits : 1), h_load / (hits ? hits : 1));
    return fails != 0;
}
