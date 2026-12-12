/* replay — real-input differential test and timing for one program, on the Mac.
 *
 *   replay [-reps N] BLOB.bin TRACE.trc SHADER.{v,f}.glsl
 *
 * TRACE.trc comes from the guest (NB05_PROF build, ngl.c fragment()): per traced fragment the
 * register file before and after the guest interpreter ran it, every texture sample the shader
 * made (unit, kind, coords, bias, lod and the texel the guest's sampler returned) and the
 * return code. Replay feeds the same register file in and answers the samples from the record,
 * checking that the coordinates asked for are bit-identical to the guest's, so the shader is
 * tested on real uniforms, varyings and texels without the GL layer.
 *
 * Paths, each checked against the guest's own output (Rout, rc):
 *   interp  runtime-compiled program, interpreter (native table ignored)
 *   loaded  program loaded from the NGSB blob, interpreter
 *   native  loaded program + linked native function (tools/ngsl_native.c or aotgen output)
 * native compares the full register file when built with write-back all, else the outputs.
 * Timing: N passes over all records per path, ns per invocation (Mac, arm64; sample replay
 * cost included in all paths alike). */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "ngsl.h"
#include "ngsl_cache.h"

typedef struct { int nregs, rc, ns; float *rin, *rout, *samp; } trec;
typedef struct { const trec *t; int i, bad; } rctx;

static void *slurp(const char *p, size_t *n) {
    FILE *f = fopen(p, "rb"); if (!f) return NULL;
    fseek(f, 0, SEEK_END); long m = ftell(f); fseek(f, 0, SEEK_SET);
    char *b = malloc((size_t)m + 1); size_t r = fread(b, 1, (size_t)m, f); b[r] = 0; fclose(f); if (n) *n = r; return b;
}
static int beq(float a, float b) { return !memcmp(&a, &b, 4); }
static void rsample(void *u, int unit, int kind, const float *c, float bias, float lod, float out[4]) {
    rctx *x = (rctx *)u;
    if (x->i >= x->t->ns) { x->bad = 1; out[0] = out[1] = out[2] = 0; out[3] = 1; return; }
    const float *q = x->t->samp + 11 * x->i++;
    if (q[0] != (float)unit || q[1] != (float)kind || !beq(q[2], c[0]) || !beq(q[3], c[1]) || (kind && !beq(q[4], c[2])) ||
        !beq(q[5], bias) || !beq(q[6], lod)) x->bad = 1;
    memcpy(out, q + 7, 16);
}
static double now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e9 + t.tv_nsec; }

int main(int argc, char **argv) {
    int reps = 200, ai = 1;
    if (argc > 2 && !strcmp(argv[1], "-reps")) { reps = atoi(argv[2]); ai = 3; }
    if (argc - ai < 3) { fprintf(stderr, "usage: %s [-reps N] BLOB.bin TRACE.trc SHADER.glsl\n", argv[0]); return 2; }
    size_t bl, tl; unsigned char *blob = slurp(argv[ai], &bl), *tr = slurp(argv[ai + 1], &tl); char *src = slurp(argv[ai + 2], NULL);
    if (!blob || !tr || !src) { fprintf(stderr, "cannot read inputs\n"); return 2; }
    int stage = strstr(argv[ai + 2], ".f.") ? NGSL_FRAGMENT : NGSL_VERTEX;
    /* parse trace */
    trec *T = NULL; int nt = 0, cap = 0; size_t o = 0;
    while (o + 16 <= tl) {
        int h[4]; memcpy(h, tr + o, 16);
        if (h[0] != 0x5254424e || h[1] <= 0 || h[1] > 4096 || h[3] < 0 || h[3] > 64) { fprintf(stderr, "bad trace record at %zu\n", o); return 2; }
        size_t need = 16 + 8 * (size_t)h[1] + 44 * (size_t)h[3];
        if (o + need > tl) break;
        if (nt == cap) { cap = cap ? cap * 2 : 64; T = realloc(T, sizeof *T * cap); }
        T[nt].nregs = h[1]; T[nt].rc = h[2]; T[nt].ns = h[3];
        T[nt].rin = (float *)(tr + o + 16); T[nt].rout = T[nt].rin + h[1]; T[nt].samp = T[nt].rout + h[1];
        nt++; o += need;
    }
    /* the three program instances */
    ngsl_cache_disable = 1; ngsl_aot_disable = 1;
    ngsl_shader *si = ngsl_compile(stage, src);
    ngsl_aot_disable = 0; ngsl_cache_disable = 0;
    if (ngsl_cache_attach(blob, bl)) { fprintf(stderr, "blob rejected (%u)\n", ngsl_cache_get_stats().reject_reason); return 2; }
    ngsl_aot_disable = 1; ngsl_shader *sl = ngsl_compile(stage, src); ngsl_aot_disable = 0;
    ngsl_shader *sn = ngsl_compile(stage, src);
    if (!si->ok || !sl->borrowed || !sn->borrowed) { fprintf(stderr, "program not served from the blob\n"); return 2; }
    if (si->nregs != T[0].nregs) { fprintf(stderr, "trace is for a %d-register program, shader has %d\n", T[0].nregs, si->nregs); return 2; }
    int live = getenv("NB05_LIVE") != NULL;
    unsigned char *outm = calloc((size_t)si->nregs, 1);
    for (int k = 0; k < 4; k++) { outm[si->fragcolor_off + k] = 1; if (si->writes_fragdata) outm[si->fragdata_off + k] = 1; }
    printf("program %016llx: %d trace records, %d registers, native %s (%s)\n", (unsigned long long)si->phash, nt, si->nregs,
           sn->aot ? "linked" : "MISSING", live ? "outputs compared" : "full register file compared");
    const char *name[3] = { "interp", "loaded", "native" }; ngsl_shader *S[3] = { si, sl, sn };
    float *R = malloc(4 * (size_t)si->nregs);
    int fail = 0;
    for (int p = 0; p < 3; p++) {
        if (p == 2 && !sn->aot) { fail++; continue; }
        int bad = 0, sbad = 0;
        for (int i = 0; i < nt; i++) {
            memcpy(R, T[i].rin, 4 * (size_t)si->nregs);
            rctx x = { &T[i], 0, 0 }; ngsl_env e = { &x, rsample };
            int rc = ngsl_exec(S[p], R, &e);
            if (x.bad || x.i != T[i].ns) sbad++;
            int diff = rc != T[i].rc;
            for (int k = 0; k < si->nregs && !diff; k++) if ((p < 2 || !live || outm[k]) && !beq(R[k], T[i].rout[k])) diff = 1;
            bad += diff;
        }
        printf("  %-7s vs guest: %d/%d records identical, texture requests %s\n", name[p], nt - bad, nt, sbad ? "DIFFER" : "identical");
        fail += bad + sbad;
    }
    /* timing */
    double ns[3] = { 0 };
    for (int p = 0; p < 3; p++) {
        if (p == 2 && !sn->aot) continue;
        double best = 1e300;
        for (int round = 0; round < 5; round++) {
            double t0 = now_ns();
            for (int r = 0; r < reps; r++) for (int i = 0; i < nt; i++) {
                memcpy(R, T[i].rin, 4 * (size_t)si->nregs);
                rctx x = { &T[i], 0, 0 }; ngsl_env e = { &x, rsample };
                ngsl_exec(S[p], R, &e);
            }
            double dt = (now_ns() - t0) / ((double)reps * nt);
            if (dt < best) best = dt;
        }
        ns[p] = best;
    }
    /* the same loop without the shader: register-file copy + call overhead floor */
    double best = 1e300;
    for (int round = 0; round < 5; round++) {
        double t0 = now_ns();
        for (int r = 0; r < reps; r++) for (int i = 0; i < nt; i++) { memcpy(R, T[i].rin, 4 * (size_t)si->nregs); __asm__ volatile("" ::: "memory"); }
        double dt = (now_ns() - t0) / ((double)reps * nt); if (dt < best) best = dt;
    }
    printf("  Mac arm64 ns/invocation (best of 5, incl. %.1f ns register copy): interp %.1f  loaded %.1f  native %.1f  -> native %.2fx interp\n",
           best, ns[0], ns[1], ns[2], ns[2] > 0 ? (ns[0] - best) / (ns[2] - best) : 0);
    printf("%s replay\n", fail ? "FAIL" : "PASS");
    return fail != 0;
}
