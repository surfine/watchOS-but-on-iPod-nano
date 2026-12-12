/* ngsl_meta — print one JSON line per shader: what ngsl compiles it to.
 *   ngsl_meta FILE.{v,f}.glsl ...
 * Uses the guest's own sw/ngsl.c (nanogles-base copy), so the interface and IR
 * numbers are exactly what the device sees. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "ngsl.h"

static char *slurp(const char *p, long *n) {
    FILE *f = fopen(p, "rb"); if (!f) return NULL;
    fseek(f, 0, SEEK_END); *n = ftell(f); fseek(f, 0, SEEK_SET);
    char *b = malloc((size_t)*n + 1); size_t r = fread(b, 1, (size_t)*n, f); b[r] = 0; fclose(f); return b;
}
static void jstr(const char *s) {
    putchar('"');
    for (; *s; s++) { unsigned c = (unsigned char)*s;
        if (c == '"' || c == '\\') printf("\\%c", c); else if (c == '\n') printf("\\n"); else if (c < 32) printf("\\u%04x", c); else putchar(c); }
    putchar('"');
}
static void vars(const char *k, const ngsl_var *v, int n) {
    printf(",\"%s\":[", k);
    for (int i = 0; i < n; i++) { if (i) putchar(',');
        printf("{\"name\":"); jstr(v[i].name);
        printf(",\"gltype\":%u,\"count\":%d,\"esize\":%d,\"used\":%d,\"loc\":%d}", v[i].gltype, v[i].count, v[i].esize, v[i].used, v[i].loc); }
    putchar(']');
}
int main(int argc, char **argv) {
    for (int i = 1; i < argc; i++) {
        long n; char *src = slurp(argv[i], &n); if (!src) continue;
        int stage = strstr(argv[i], ".f.") ? NGSL_FRAGMENT : NGSL_VERTEX;
        struct timespec t0, t1; clock_gettime(CLOCK_MONOTONIC, &t0);
        ngsl_shader *s = ngsl_compile(stage, src);
        clock_gettime(CLOCK_MONOTONIC, &t1);
        double us = (t1.tv_sec - t0.tv_sec) * 1e6 + (t1.tv_nsec - t0.tv_nsec) / 1e3;
        printf("{\"file\":"); jstr(argv[i]);
        printf(",\"stage\":\"%s\",\"ok\":%d,\"log\":", stage ? "fragment" : "vertex", s->ok); jstr(s->log ? s->log : "");
        printf(",\"ncode\":%d,\"nregs\":%d,\"fast\":%d,\"phash\":\"%016llx\",\"uses_discard\":%d,\"host_compile_us\":%.1f",
               s->ncode, s->nregs, s->xop != NULL, (unsigned long long)s->phash, s->uses_discard, us);
        int ops[80] = {0}; for (int k = 0; k < s->ncode; k++) if (s->code[k].op < 80) ops[s->code[k].op]++;
        printf(",\"opcount\":["); for (int k = 0; k < 80; k++) printf("%s%d", k ? "," : "", ops[k]); putchar(']');
        vars("attributes", s->attribs, s->nattribs); vars("uniforms", s->uniforms, s->nuniforms); vars("varyings", s->varyings, s->nvaryings);
        printf("}\n");
        ngsl_free(s); free(src);
    }
    return 0;
}
