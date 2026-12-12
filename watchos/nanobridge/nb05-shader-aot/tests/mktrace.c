/* mktrace — synthetic trace (same format as the guest's) from random inputs, for testing the
 * replay/emulation pipeline before real traces exist. Not used for any reported number. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ngsl.h"
static float S[64][11]; static int ns;
static unsigned rng = 5; static float rnd(void) { rng = rng * 1664525u + 1013904223u; return (float)(rng >> 8) / 16777216.f; }
static void smp(void *u, int unit, int kind, const float *c, float bias, float lod, float out[4]) {
    for (int k = 0; k < 4; k++) out[k] = rnd();
    float *q = S[ns++]; q[0] = unit; q[1] = kind; q[2] = c[0]; q[3] = c[1]; q[4] = kind ? c[2] : 0; q[5] = bias; q[6] = lod; memcpy(q + 7, out, 16);
}
int main(int argc, char **argv) {
    FILE *f = fopen(argv[1], "rb"); fseek(f, 0, 2); long n = ftell(f); fseek(f, 0, 0); char *src = malloc(n + 1); fread(src, 1, n, f); src[n] = 0;
    ngsl_shader *s = ngsl_compile(strstr(argv[1], ".f.") ? 1 : 0, src);
    FILE *o = fopen(argv[2], "wb"); float *R = malloc(4 * s->nregs), *I = malloc(4 * s->nregs);
    for (int t = 0; t < 128; t++) {
        memcpy(R, s->init, 4 * s->nregs);
        const ngsl_var *L[2] = { s->uniforms, s->varyings }; int N[2] = { s->nuniforms, s->nvaryings };
        for (int j = 0; j < 2; j++) for (int i = 0; i < N[j]; i++) for (int k = 0; k < L[j][i].count * L[j][i].esize; k++) R[L[j][i].off + k] = (j == 0 && L[j][i].gltype >= 0x8b5e) ? (float)i : rnd();
        memcpy(I, R, 4 * s->nregs); ns = 0;
        ngsl_env e = { 0, smp }; int rc = ngsl_exec(s, R, &e);
        int h[4] = { 0x5254424e, s->nregs, rc, ns }; fwrite(h, 16, 1, o); fwrite(I, 4, s->nregs, o); fwrite(R, 4, s->nregs, o); fwrite(S, 44, ns, o);
    }
    fclose(o); return 0;
}
