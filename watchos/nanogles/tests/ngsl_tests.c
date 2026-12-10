/* ngsl_tests.c — native tests for the GLSL compiler/VM.
 * Usage: ngsl_tests [corpus.txt ...]  (corpus: "=== ..." separated shader sources;
 * stage is inferred: sources containing gl_Position are vertex shaders). */
#include "ngsl.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_fail, g_run;
static void check(int ok, const char *what) { g_run++; if (!ok) g_fail++; printf("  %-60s %s\n", what, ok ? "OK" : "FAIL"); }

static const ngsl_var *find(const ngsl_var *v, int n, const char *name) {
    for (int i = 0; i < n; i++) if (!strcmp(v[i].name, name)) return &v[i];
    return NULL;
}

static void tex_sample(void *u, int unit, int kind, const float *c, float bias, float lod, float out[4]) {
    (void)u; (void)bias; (void)lod;
    out[0] = c[0]; out[1] = c[1]; out[2] = kind ? c[2] : (float)unit; out[3] = 1;
}

/* run a fragment shader whose result is gl_FragColor, with named float uniforms */
static int run_fs(const char *src, float out[4], const char *uname, const float *uval, int un) {
    ngsl_shader *s = ngsl_compile(NGSL_FRAGMENT, src);
    if (!s->ok) { printf("    log: %s", s->log); ngsl_free(s); return -2; }
    float *R = malloc(sizeof(float) * s->nregs);
    memcpy(R, s->init, sizeof(float) * s->nregs);
    if (uname) { const ngsl_var *v = find(s->uniforms, s->nuniforms, uname); if (v) memcpy(R + v->off, uval, sizeof(float) * un); }
    ngsl_env env = { NULL, tex_sample };
    int rc = ngsl_exec(s, R, &env);
    memcpy(out, R + (s->writes_fragdata ? s->fragdata_off : s->fragcolor_off), sizeof(float) * 4);
    free(R); ngsl_free(s);
    return rc;
}

static int near4(const float *a, float x, float y, float z, float w) {
    return fabsf(a[0] - x) < 1e-5 && fabsf(a[1] - y) < 1e-5 && fabsf(a[2] - z) < 1e-5 && fabsf(a[3] - w) < 1e-5;
}

int main(int argc, char **argv) {
    float o[4];
    printf("[S01] arithmetic, swizzle, constructors\n");
    check(run_fs("void main(){ vec3 a = vec3(1.0, 2.0, 3.0); gl_FragColor = vec4(a.zyx * 2.0, a.x + a.y); }", o, 0, 0, 0) == 0 && near4(o, 6, 4, 2, 3), "vec3 swizzle * scalar");
    check(run_fs("void main(){ mat2 m = mat2(1.0,2.0,3.0,4.0); vec2 v = m * vec2(1.0, 1.0); gl_FragColor = vec4(v, (vec2(1.0,0.0)*m)); }", o, 0, 0, 0) == 0 && near4(o, 4, 6, 1, 3), "mat2*vec2 column-major, vec*mat");
    check(run_fs("void main(){ mat3 m = mat3(2.0); vec3 v = m * vec3(1.0,2.0,3.0); gl_FragColor = vec4(v, m[1][1]); }", o, 0, 0, 0) == 0 && near4(o, 2, 4, 6, 2), "mat3(scalar) diagonal + m[i][j]");
    check(run_fs("void main(){ vec4 c = vec4(0.0); c.yw = vec2(5.0, 7.0); c.x += 1.0; gl_FragColor = c; }", o, 0, 0, 0) == 0 && near4(o, 1, 5, 0, 7), "swizzle store + compound assign");
    printf("[S02] control flow, functions, int semantics\n");
    check(run_fs("float f(float x){ if (x > 1.0) return 2.0*x; return x; }\nvoid main(){ float s = 0.0; for (int i = 0; i < 4; i++) { if (i == 2) continue; s += f(float(i)); } gl_FragColor = vec4(s, float(7/2), float(-7/2), 1.0); }", o, 0, 0, 0) == 0 && near4(o, 0 + 1 + 6, 3, -3, 1), "for/continue/user function/int division truncates");
    check(run_fs("void g(inout vec2 p, out float q){ p *= 2.0; q = p.x + p.y; }\nvoid main(){ vec2 p = vec2(1.0, 2.0); float q; g(p, q); gl_FragColor = vec4(p, q, 0.0); }", o, 0, 0, 0) == 0 && near4(o, 2, 4, 6, 0), "inout/out parameters");
    check(run_fs("void main(){ bool b = 1.0 < 2.0 && 3.0 > 4.0; gl_FragColor = vec4(b ? 1.0 : 0.0, (true ^^ false) ? 1.0 : 0.0, any(bvec2(false,true)) ? 1.0 : 0.0, 1.0); }", o, 0, 0, 0) == 0 && near4(o, 0, 1, 1, 1), "&& ?: ^^ any()");
    check(run_fs("void main(){ if (1.0 < 2.0) discard; gl_FragColor = vec4(1.0); }", o, 0, 0, 0) == 1, "discard returns 1");
    printf("[S03] builtins\n");
    check(run_fs("void main(){ gl_FragColor = vec4(smoothstep(0.0, 1.0, 0.5), mix(2.0, 4.0, 0.25), clamp(5.0, 0.0, 1.0), mod(-1.0, 3.0)); }", o, 0, 0, 0) == 0 && near4(o, 0.5, 2.5, 1, 2), "smoothstep mix clamp mod");
    check(run_fs("void main(){ vec3 n = normalize(vec3(3.0, 0.0, 4.0)); gl_FragColor = vec4(n, dot(n, vec3(0.0,0.0,1.0))); }", o, 0, 0, 0) == 0 && near4(o, 0.6f, 0, 0.8f, 0.8f), "normalize dot");
    check(run_fs("uniform sampler2D t; uniform mediump vec4 k; void main(){ gl_FragColor = texture2D(t, k.xy) * k.w; }", o, "k", (float[]){ 0.25f, 0.5f, 0, 2 }, 4) == 0 && near4(o, 0.5f, 1, 0, 2), "texture2D through env + uniform");
    printf("[S04] preprocessor\n");
    check(run_fs("#define K 3.0\n#define SQ(x) ((x)*(x))\n#if defined(K) && 1\nvoid main(){ gl_FragColor = vec4(SQ(K)); }\n#else\nerror\n#endif\n", o, 0, 0, 0) == 0 && near4(o, 9, 9, 9, 9), "object + function-like macros, #if defined");
    check(run_fs("    #extension GL_OES_standard_derivatives : enable\n    precision highp float;\n    precision lowp sampler2D;\n    #line 0\nvoid main(){ gl_FragData[0] = vec4(1.0, 0.0, 0.0, 1.0); }", o, 0, 0, 0) == 0 && near4(o, 1, 0, 0, 1), "Jet prelude + gl_FragData[0]");
    printf("[S05] errors are errors\n");
    {
        const char *bad[] = { "void main(){ gl_FragColor = 1.0; }", "void main(){ float x = 1; }",
            "void main(){ gl_FragColor = vec4(dFdx(1.0)); }", "void main(){ undeclared = 1.0; }",
            "uniform float u; void main(){ u = 1.0; }", "void main(){ gl_FragColor = vec3(1.0); }", "void main() {", NULL };
        for (int i = 0; bad[i]; i++) {
            ngsl_shader *s = ngsl_compile(NGSL_FRAGMENT, bad[i]);
            char what[96]; snprintf(what, sizeof what, "rejects #%d (%.40s)", i, s->log);
            for (char *p = what; *p; p++) if (*p == '\n') *p = ' ';
            check(!s->ok && strstr(s->log, "ERROR") != NULL, what);
            ngsl_free(s);
        }
    }
    printf("[S06] real corpus\n");
    int corpus_ok = 0, corpus_n = 0;
    for (int ai = 1; ai < argc; ai++) {
        FILE *f = fopen(argv[ai], "rb"); if (!f) { printf("  cannot open %s\n", argv[ai]); g_fail++; continue; }
        fseek(f, 0, SEEK_END); long L = ftell(f); fseek(f, 0, SEEK_SET);
        char *buf = calloc(1, L + 1); fread(buf, 1, L, f); fclose(f);
        char *p = buf;
        while ((p = strstr(p, "=== "))) {
            char *body = strchr(p, '\n'); if (!body) break; body++;
            char *next = strstr(body, "\n=== ");
            size_t len = next ? (size_t)(next - body) : strlen(body);
            char *src = malloc(len + 1); memcpy(src, body, len); src[len] = 0;
            int stage = strstr(src, "gl_Position") ? NGSL_VERTEX : NGSL_FRAGMENT;
            ngsl_shader *s = ngsl_compile(stage, src);
            /* SpriteKit SKShader snippets rely on symbols SpriteKit prepends
             * (u_texture, v_tex_coord, custom SKUniforms): not standalone. */
            if (!s->ok && strstr(src, "void main") && strstr(s->log, "undeclared identifier") &&
                (strstr(src, "u_texture") || strstr(src, "v_tex_coord"))) {
                printf("  SKIP fs (SpriteKit snippet, not standalone) %.50s...\n", src);
                ngsl_free(s); free(src); p = next ? next + 1 : body + len; continue;
            }
            corpus_n++;
            if (s->ok) corpus_ok++;
            else printf("  FAIL %s %.60s...\n    %s", stage ? "fs" : "vs", src, s->log);
            ngsl_free(s); free(src);
            p = next ? next + 1 : body + len;
        }
        free(buf);
    }
    if (corpus_n) { char w[80]; snprintf(w, sizeof w, "corpus compiles %d/%d", corpus_ok, corpus_n); check(corpus_ok == corpus_n, w); }
    printf("RESULT: %s (%d checks, %d failed)\n", g_fail ? "FAIL" : "PASS", g_run, g_fail);
    return g_fail ? 1 : 0;
}
