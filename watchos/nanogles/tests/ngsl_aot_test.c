/* ngsl_aot_test — the AOT code must be bit-identical to the interpreter.
 *
 *   ngsl_aot_test [-n TRIALS] SHADER.{v,f}.glsl ...
 *
 * Linked with a file written by tools/ngsl_aotgen.c for the same inputs. For each
 * shader: compile it (picking up s->aot from the generated table), then run
 * TRIALS invocations with random interface values through both the interpreter
 * (s->aot temporarily NULL) and the AOT function, from identical register files.
 * PASS needs every shader to have AOT code, identical return values, and every
 * register byte-identical after every invocation (NaN payloads included). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <limits.h>
#include "ngsl.h"

static char *slurp(const char *p) {
    FILE *f = fopen(p, "rb"); if (!f) return NULL;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    char *b = (char *)malloc((size_t)n + 1); if (!b) { fclose(f); return NULL; }
    size_t r = fread(b, 1, (size_t)n, f); b[r] = 0; fclose(f); return b;
}
static uint32_t rng_s = 12345;
static float rnd(void) { rng_s = rng_s * 1664525u + 1013904223u; return ((float)(rng_s >> 8) / 16777216.f) * 4.f - 2.f; }
static void sample(void *u, int unit, int kind, const float *c, float bias, float lod, float out[4]) {
    (void)u; float x = c[0], y = c[1], z = kind ? c[2] : 0.f;
    float b = isnan(bias) ? 0.f : bias;
    out[0] = fmodf(fabsf(x * 3.1f + unit), 1.f); out[1] = fmodf(fabsf(y * 2.3f + z), 1.f);
    out[2] = fmodf(fabsf(x * y + b + lod), 1.f); out[3] = 0.5f;
}
static void fill(const ngsl_var *v, int n, float *R) {
    for (int i = 0; i < n; i++) for (int k = 0; k < v[i].count * v[i].esize; k++) R[v[i].off + k] = rnd();
}

int main(int argc, char **argv) {
    int trials = 200, ai = 1, bad = 0, total = 0, noaot = 0, inv = 0;
    if (argc > 2 && !strcmp(argv[1], "-n")) {
        char *end;
        long n = strtol(argv[2], &end, 10);
        if (end == argv[2] || *end || n <= 0 || n > INT_MAX) {
            fprintf(stderr, "Invalid trial count: %s\n", argv[2]);
            return 2;
        }
        trials = (int)n;
        ai = 3;
    }
    ngsl_env env = { 0, sample };
    for (int i = ai; i < argc; i++) {
        const char *p = argv[i];
        int stage = strstr(p, ".f.") ? NGSL_FRAGMENT : strstr(p, ".v.") ? NGSL_VERTEX : -1;
        char *src = stage < 0 ? NULL : slurp(p);
        if (!src) {
            fprintf(stderr, "FAIL %s: unreadable file or unknown shader stage\n", p);
            bad++;
            continue;
        }
        ngsl_shader *s = ngsl_compile(stage, src);
        if (!s || !s->ok || !s->xop) {
            fprintf(stderr, "FAIL %s: shader did not compile to specialized code\n", p);
            bad++;
            ngsl_free(s);
            free(src);
            continue;
        }
        total++;
        if (!s->aot) { printf("FAIL %s: no AOT code (hash %016llx)\n", p, (unsigned long long)s->phash); bad++; noaot++; ngsl_free(s); free(src); continue; }
        int (*fn)(float *, const ngsl_env *) = s->aot;
        float *R1 = (float *)malloc(sizeof(float) * (size_t)s->nregs), *R2 = (float *)malloc(sizeof(float) * (size_t)s->nregs);
        int diff = 0;
        for (int t = 0; t < trials && !diff; t++) {
            memcpy(R1, s->init, sizeof(float) * (size_t)s->nregs);
            fill(s->uniforms, s->nuniforms, R1); fill(s->attribs, s->nattribs, R1); fill(s->varyings, s->nvaryings, R1);
            if (s->fragcoord_off >= 0) for (int k = 0; k < 4; k++) R1[s->fragcoord_off + k] = rnd() * 100.f;
            if (s->frontfacing_off >= 0) R1[s->frontfacing_off] = (t & 1) ? 1.f : 0.f;
            memcpy(R2, R1, sizeof(float) * (size_t)s->nregs);
            s->aot = NULL; int r1 = ngsl_exec(s, R1, &env);
            s->aot = fn;   int r2 = ngsl_exec(s, R2, &env);
            inv++;
            if (r1 != r2 || memcmp(R1, R2, sizeof(float) * (size_t)s->nregs)) {
                int at = -1; for (int k = 0; k < s->nregs; k++) if (memcmp(&R1[k], &R2[k], 4)) { at = k; break; }
                printf("FAIL %s trial %d: ret %d/%d, first register diff R[%d] %.9g vs %.9g\n", p, t, r1, r2, at, at >= 0 ? R1[at] : 0, at >= 0 ? R2[at] : 0);
                diff = 1;
            }
        }
        if (diff) bad++;
        free(R1); free(R2); ngsl_free(s); free(src);
    }
    printf("%s ngsl_aot_test: %d shaders, %d invocations, %d failed (%d without AOT code)\n", bad || !total ? "FAIL" : "PASS", total, inv, bad, noaot);
    return bad || !total;
}
