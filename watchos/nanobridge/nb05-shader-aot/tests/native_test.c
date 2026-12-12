/* native_test — generated native code (tools/ngsl_native.c, linked in) vs the interpreter.
 *
 *   native_test [-live] [-n TRIALS] SHADER.{v,f}.glsl ...
 *
 * Default (write-back all): every register and the return code byte-identical after every
 * invocation, NaN payloads included (same check as upstream tests/ngsl_aot_test.c).
 * -live (write-back live): return code and every output ngl reads (gl_FragColor/gl_FragData,
 * gl_Position/gl_PointSize/varyings) byte-identical; and the register files persist across the
 * TRIALS invocations of a shader (only inputs are rewritten), so a program that reads state left
 * by its previous invocation and was not written back would diverge here.
 * (Both start from init, as ngl does once per draw: constants are only ever the init values.) */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ngsl.h"

static char *slurp(const char *p) {
    FILE *f = fopen(p, "rb"); if (!f) return NULL;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    char *b = malloc((size_t)n + 1); size_t r = fread(b, 1, (size_t)n, f); b[r] = 0; fclose(f); return b;
}
static uint32_t rng = 99;
static float rnd(void) { rng = rng * 1664525u + 1013904223u; return ((float)(rng >> 8) / 16777216.f) * 4.f - 2.f; }
static void sample(void *u, int unit, int kind, const float *c, float bias, float lod, float out[4]) {
    (void)u; float b = isnan(bias) ? 0.f : bias;
    out[0] = fmodf(fabsf(c[0] * 3.1f + unit), 1.f); out[1] = fmodf(fabsf(c[1] * 2.3f + (kind ? c[2] : 0)), 1.f);
    out[2] = fmodf(fabsf(c[0] * c[1] + b + lod), 1.f); out[3] = 0.5f;
}
static void fill(const ngsl_var *v, int n, float *R, float *S) {
    for (int i = 0; i < n; i++) for (int k = 0; k < v[i].count * v[i].esize; k++) { float x = rnd(); R[v[i].off + k] = x; if (S) S[v[i].off + k] = x; }
}

int main(int argc, char **argv) {
    int live = 0, trials = 200, ai = 1;
    for (; ai < argc && argv[ai][0] == '-'; ai++) {
        if (!strcmp(argv[ai], "-live")) live = 1;
        else if (!strcmp(argv[ai], "-n")) trials = atoi(argv[++ai]);
    }
    ngsl_env env = { 0, sample };
    int total = 0, bad = 0, nonat = 0; long inv = 0;
    for (int i = ai; i < argc; i++) {
        int stage = strstr(argv[i], ".f.") ? NGSL_FRAGMENT : NGSL_VERTEX;
        char *src = slurp(argv[i]); if (!src) continue;
        ngsl_shader *s = ngsl_compile(stage, src);
        if (!s->ok || !s->xop) { ngsl_free(s); free(src); continue; }
        total++;
        if (!s->aot) { nonat++; ngsl_free(s); free(src); continue; }
        int (*fn)(float *, const ngsl_env *) = s->aot;
        int nr = s->nregs;
        unsigned char *out = calloc((size_t)nr, 1), *isconst = calloc((size_t)nr, 1);
        if (s->stage == NGSL_FRAGMENT) { for (int k = 0; k < 4; k++) { out[s->fragcolor_off + k] = 1; if (s->writes_fragdata) out[s->fragdata_off + k] = 1; } }
        else { for (int k = 0; k < 4; k++) out[s->pos_off + k] = 1; if (s->psize_off >= 0) out[s->psize_off] = 1;
               for (int v = 0; v < s->nvaryings; v++) for (int k = 0; k < s->varyings[v].count * s->varyings[v].esize; k++) out[s->varyings[v].off + k] = 1; }
        float *A = malloc(4 * (size_t)nr), *B = malloc(4 * (size_t)nr);
        memcpy(A, s->init, 4 * (size_t)nr);
        memcpy(B, A, 4 * (size_t)nr);
        int diff = 0;
        for (int t = 0; t < trials && !diff; t++) {
            if (!live) { memcpy(A, s->init, 4 * (size_t)nr); }
            fill(s->uniforms, s->nuniforms, A, live ? B : NULL); fill(s->attribs, s->nattribs, A, live ? B : NULL);
            if (stage == NGSL_FRAGMENT) fill(s->varyings, s->nvaryings, A, live ? B : NULL);
            if (s->fragcoord_off >= 0) for (int k = 0; k < 4; k++) { A[s->fragcoord_off + k] = rnd() * 100.f; if (live) B[s->fragcoord_off + k] = A[s->fragcoord_off + k]; }
            if (s->frontfacing_off >= 0) { A[s->frontfacing_off] = (float)(t & 1); if (live) B[s->frontfacing_off] = A[s->frontfacing_off]; }
            if (!live) memcpy(B, A, 4 * (size_t)nr);
            s->aot = NULL; int r1 = ngsl_exec(s, A, &env);
            s->aot = fn;   int r2 = ngsl_exec(s, B, &env);
            inv++;
            if (r1 != r2) diff = 1;
            for (int k = 0; k < nr && !diff; k++) if ((!live || out[k]) && memcmp(&A[k], &B[k], 4)) {
                printf("FAIL %s trial %d: R[%d] %.9g vs %.9g\n", argv[i], t, k, A[k], B[k]); diff = 1;
            }
            if (r1 != r2) printf("FAIL %s trial %d: rc %d vs %d\n", argv[i], t, r1, r2);
        }
        bad += diff;
        free(A); free(B); free(out); free(isconst); ngsl_free(s); free(src);
    }
    printf("%s native_test (%s): %d programs, %d with native code, %ld invocations, %d failed\n",
           bad || total == nonat ? "FAIL" : "PASS", live ? "write-back live, persistent state" : "write-back all, full register file",
           total, total - nonat, inv, bad);
    return bad || total == nonat;
}
