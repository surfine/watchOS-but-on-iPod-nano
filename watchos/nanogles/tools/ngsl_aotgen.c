/* ngsl_aotgen — Mac-side ahead-of-time compiler for NanoGLES shaders.
 *
 *   ngsl_aotgen OUT.c SHADER.{v,f}.glsl ...
 *
 * Each input is compiled with the same sw/ngsl.c the guest uses (same peephole,
 * same pre-decoded fast forms), then written out as one C function that does
 * exactly what ngsl_exec's fast loop does for that program: the same float
 * operations in the same order on the same registers, the same runaway budget,
 * the same return values. Instructions the fast loop runs through gen1() call
 * ngsl_exec_ins() on a copy of the instruction, so their semantics are shared
 * code, not a reimplementation. What disappears is the per-instruction dispatch
 * and operand decoding: register offsets become constants.
 *
 * The output links into the guest dylib; ngsl_compile() looks shaders up by
 * ngsl_program_hash(). The stage is taken from the file name (".v." / ".f.").
 * Shader sources are Apple-derived: inputs and output stay local, never committed. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ngsl.h"

enum {   /* must match sw/ngsl.c */
    OP_END, OP_MOV, OP_SWZ, OP_JMP, OP_JZ, OP_JNZ, OP_CALL, OP_RET, OP_DISCARD,
    OP_ADD, OP_SUB, OP_MUL, OP_DIV, OP_DIVI, OP_MIN, OP_MAX, OP_POW, OP_ATAN2, OP_STEP, OP_MOD,
    OP_LT, OP_LE, OP_GT, OP_GE, OP_EQ, OP_NE, OP_AND, OP_OR, OP_XOR,
    OP_NEG, OP_NOT, OP_ABS, OP_SIGN, OP_FLOOR, OP_CEIL, OP_FRACT, OP_SQRT, OP_ISQRT, OP_EXP, OP_LOG,
    OP_EXP2, OP_LOG2, OP_SIN, OP_COS, OP_TAN, OP_ASIN, OP_ACOS, OP_ATAN, OP_RAD, OP_DEG, OP_TOINT, OP_TOBOOL,
    OP_CLAMP, OP_MIX, OP_SSTEP,
    OP_DOT, OP_LEN, OP_DIST, OP_NORM, OP_CROSS, OP_REFLECT, OP_REFRACT, OP_FACEFWD,
    OP_ALLEQ, OP_ANY, OP_ALL,
    OP_MATVEC, OP_VECMAT, OP_MATMAT,
    OP_LDX, OP_STX,
    OP_TEX2D, OP_TEXCUBE
};

/* gen1's element expressions (x = first operand, y = second), verbatim */
static const char *binop(int op) {
    switch (op) {
    case OP_ADD: return "x + y"; case OP_SUB: return "x - y"; case OP_MUL: return "x * y"; case OP_DIV: return "x / y";
    case OP_DIVI: return "y != 0.f ? (float)(int)(x / y) : 0.f";
    case OP_MIN: return "y < x ? y : x"; case OP_MAX: return "x < y ? y : x";
    case OP_POW: return "powf(x, y)"; case OP_ATAN2: return "atan2f(x, y)";
    case OP_STEP: return "y < x ? 0.f : 1.f"; case OP_MOD: return "x - y * floorf(x / y)";
    case OP_LT: return "x < y"; case OP_LE: return "x <= y"; case OP_GT: return "x > y"; case OP_GE: return "x >= y";
    case OP_EQ: return "x == y"; case OP_NE: return "x != y";
    case OP_AND: return "(x != 0.f) && (y != 0.f)"; case OP_OR: return "(x != 0.f) || (y != 0.f)"; case OP_XOR: return "(x != 0.f) != (y != 0.f)";
    }
    return NULL;
}
static const char *unop(int op) {
    switch (op) {
    case OP_NEG: return "-x"; case OP_NOT: return "x == 0.f"; case OP_ABS: return "fabsf(x)";
    case OP_SIGN: return "x > 0 ? 1.f : x < 0 ? -1.f : 0.f"; case OP_FLOOR: return "floorf(x)"; case OP_CEIL: return "ceilf(x)";
    case OP_FRACT: return "x - floorf(x)"; case OP_SQRT: return "sqrtf(x)"; case OP_ISQRT: return "1.f / sqrtf(x)";
    case OP_EXP: return "expf(x)"; case OP_LOG: return "logf(x)"; case OP_EXP2: return "exp2f(x)"; case OP_LOG2: return "log2f(x)";
    case OP_SIN: return "sinf(x)"; case OP_COS: return "cosf(x)"; case OP_TAN: return "tanf(x)";
    case OP_ASIN: return "asinf(x)"; case OP_ACOS: return "acosf(x)"; case OP_ATAN: return "atanf(x)";
    case OP_RAD: return "x * 0.017453292519943295f"; case OP_DEG: return "x * 57.29577951308232f";
    case OP_TOINT: return "(float)(int)x"; case OP_TOBOOL: return "x != 0.f";
    }
    return NULL;
}

static char *slurp(const char *p) {
    FILE *f = fopen(p, "rb"); if (!f) return NULL;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    char *b = (char *)malloc((size_t)n + 1); if (!b) { fclose(f); return NULL; }
    size_t r = fread(b, 1, (size_t)n, f); b[r] = 0; fclose(f); return b;
}

/* backward-jump budget, exactly as the fast loop: pc is already i+1 */
static void jump(FILE *o, int i, int c) {
    if (c < i + 1) fprintf(o, "if ((budget -= %d) < 0) return -1; ", i + 1 - c);
    fprintf(o, "goto L%d;", c);
}

static void emit(FILE *o, const ngsl_shader *s, const char *id) {
    const ngsl_ins *C = s->code; int nc = s->ncode;
    fprintf(o, "static const ngsl_ins __attribute__((unused)) C_%s[%d] = {\n", id, nc);
    for (int i = 0; i < nc; i++)
        fprintf(o, "  {%u,%u,%u,%u,%u,%u,%u,%u},\n", C[i].op, C[i].n, C[i].fa, C[i].fb, C[i].d, C[i].a, C[i].b, C[i].c);
    fprintf(o, "};\nstatic int aot_%s(float *R, const ngsl_env *env) {\n"
               "    long budget = 4000000; int sp = 0, stack[64]; (void)sp; (void)stack; (void)budget; (void)env;\n"
               "    goto L%d;\n", id, s->entry);
    int ncall = 0; for (int i = 0; i < nc; i++) if (C[i].op == OP_CALL) ncall++;
    for (int i = 0; i < nc; i++) {
        const ngsl_ins *I = &C[i];
        int n = I->n, fa = I->fa, sa = fa & 1, sb = (fa >> 1) & 1, d = I->d, a = I->a, b = I->b, c = I->c;
        fprintf(o, "L%d: ", i);
        switch (I->op) {
        case OP_END: fprintf(o, "return 0;\n"); continue;
        case OP_DISCARD: fprintf(o, "return 1;\n"); continue;
        case OP_JMP: jump(o, i, c); fprintf(o, "\n"); continue;
        case OP_JZ: fprintf(o, "if (R[%d] == 0.f) { ", a); jump(o, i, c); fprintf(o, " }\n"); continue;
        case OP_JNZ: fprintf(o, "if (R[%d] != 0.f) { ", a); jump(o, i, c); fprintf(o, " }\n"); continue;
        case OP_CALL: fprintf(o, "if (sp >= 64 || --budget < 0) return -1; stack[sp++] = %d; goto L%d;\n", i + 1, c); continue;
        case OP_RET:
            fprintf(o, "if (sp <= 0) return -1; switch (stack[--sp]) {");
            for (int j = 0; j < nc; j++) if (C[j].op == OP_CALL) fprintf(o, " case %d: goto L%d;", j + 1, j + 1);
            fprintf(o, " } return -1;\n"); continue;
        case OP_MOV:
            if (!sa) { fprintf(o, "{ float v = R[%d];", a); for (int k = 0; k < n; k++) fprintf(o, " R[%d] = v;", d + k); fprintf(o, " }\n"); continue; }
            if (n >= 1 && n <= 16) {
                fprintf(o, "{");
                for (int k = 0; k < n; k++) fprintf(o, " float t%d = R[%d];", k, a + k);
                for (int k = 0; k < n; k++) fprintf(o, " R[%d] = t%d;", d + k, k);
                fprintf(o, " }\n"); continue;
            }
            break;
        case OP_SWZ: {
            fprintf(o, "{");
            for (int k = 0; k < n; k++) fprintf(o, " float t%d = R[%d];", k, a + ((c >> (4 * k)) & 15));
            for (int k = 0; k < n; k++) fprintf(o, " R[%d] = t%d;", d + k, k);
            fprintf(o, " }\n"); continue;
        }
        default: {
            const char *bin = binop(I->op), *un = unop(I->op);
            if (bin) {   /* gen1 BIN: x = a[i*sa], y = b[i*sb], element by element */
                fprintf(o, "{");
                for (int k = 0; k < n; k++) fprintf(o, " { float x = R[%d], y = R[%d]; R[%d] = (%s); }", a + k * sa, b + k * sb, d + k, bin);
                fprintf(o, " }\n"); continue;
            }
            if (un) {
                fprintf(o, "{");
                for (int k = 0; k < n; k++) fprintf(o, " { float x = R[%d]; R[%d] = (%s); }", a + k * sa, d + k, un);
                fprintf(o, " }\n"); continue;
            }
            int sc = (fa >> 2) & 1;
            switch (I->op) {
            case OP_CLAMP: fprintf(o, "{");
                for (int k = 0; k < n; k++) fprintf(o, " { float x = R[%d], lo = R[%d], hi = R[%d]; R[%d] = x < lo ? lo : x > hi ? hi : x; }", a + k * sa, b + k * sb, c + k * sc, d + k);
                fprintf(o, " }\n"); continue;
            case OP_MIX: fprintf(o, "{");
                for (int k = 0; k < n; k++) fprintf(o, " { float x = R[%d], y = R[%d], t = R[%d]; R[%d] = x * (1.f - t) + y * t; }", a + k * sa, b + k * sb, c + k * sc, d + k);
                fprintf(o, " }\n"); continue;
            case OP_SSTEP: fprintf(o, "{");
                for (int k = 0; k < n; k++) fprintf(o, " { float e0 = R[%d], e1 = R[%d], x = R[%d]; float t = (x - e0) / (e1 - e0); t = t < 0 ? 0 : t > 1 ? 1 : t; R[%d] = t * t * (3.f - 2.f * t); }", a + k * sa, b + k * sb, c + k * sc, d + k);
                fprintf(o, " }\n"); continue;
            case OP_DOT: fprintf(o, "{ float s2 = 0;");
                for (int k = 0; k < n; k++) fprintf(o, " s2 += R[%d] * R[%d];", a + k, b + k);
                fprintf(o, " R[%d] = s2; }\n", d); continue;
            case OP_TEX2D:
                fprintf(o, "{ float out[4] = { 0, 0, 0, 1 }; float bias = NAN, lod = -1.f;");
                if (fa == 1) fprintf(o, " bias = R[%d];", c); else if (fa == 2) fprintf(o, " lod = R[%d];", c);
                fprintf(o, " if (env && env->sample) env->sample(env->user, (int)R[%d], 0, R + %d, bias, lod, out);"
                           " float *dd = R + %d; dd[0] = out[0]; dd[1] = out[1]; dd[2] = out[2]; dd[3] = out[3]; }\n", a, b, d);
                continue;
            case OP_LEN: fprintf(o, "{ float s2 = 0;");
                for (int k = 0; k < n; k++) fprintf(o, " s2 += R[%d] * R[%d];", a + k, a + k);
                fprintf(o, " R[%d] = sqrtf(s2); }\n", d); continue;
            case OP_DIST: fprintf(o, "{ float s2 = 0;");
                for (int k = 0; k < n; k++) fprintf(o, " { float t = R[%d] - R[%d]; s2 += t * t; }", a + k, b + k);
                fprintf(o, " R[%d] = sqrtf(s2); }\n", d); continue;
            case OP_NORM: fprintf(o, "{ float s2 = 0;");
                for (int k = 0; k < n; k++) fprintf(o, " s2 += R[%d] * R[%d];", a + k, a + k);
                fprintf(o, " float kk = 1.f / sqrtf(s2);");
                for (int k = 0; k < n; k++) fprintf(o, " R[%d] = R[%d] * kk;", d + k, a + k);
                fprintf(o, " }\n"); continue;
            case OP_MATVEC: if (n > 4) break; fprintf(o, "{ float t[4];");
                for (int r = 0; r < n; r++) { fprintf(o, " { float s2 = 0;"); for (int k = 0; k < fa; k++) fprintf(o, " s2 += R[%d] * R[%d];", a + k * n + r, b + k); fprintf(o, " t[%d] = s2; }", r); }
                for (int r = 0; r < n; r++) fprintf(o, " R[%d] = t[%d];", d + r, r);
                fprintf(o, " }\n"); continue;
            case OP_VECMAT: if (n > 4) break; fprintf(o, "{ float t[4];");
                for (int col = 0; col < n; col++) { fprintf(o, " { float s2 = 0;"); for (int r = 0; r < fa; r++) fprintf(o, " s2 += R[%d] * R[%d];", a + r, b + col * fa + r); fprintf(o, " t[%d] = s2; }", col); }
                for (int col = 0; col < n; col++) fprintf(o, " R[%d] = t[%d];", d + col, col);
                fprintf(o, " }\n"); continue;
            case OP_TEXCUBE:
                fprintf(o, "{ float out[4] = { 0, 0, 0, 1 }; float bias = NAN, lod = -1.f;");
                if (fa == 1) fprintf(o, " bias = R[%d];", c); else if (fa == 2) fprintf(o, " lod = R[%d];", c);
                fprintf(o, " if (env && env->sample) env->sample(env->user, (int)R[%d], 1, R + %d, bias, lod, out);"
                           " float *dd = R + %d; dd[0] = out[0]; dd[1] = out[1]; dd[2] = out[2]; dd[3] = out[3]; }\n", a, b, d);
                continue;
            default: break;
            }
            break;
        }
        }
        fprintf(o, "if (ngsl_exec_ins(&C_%s[%d], R, env) < 0) return -1;\n", id, i);
    }
    fprintf(o, "}\n\n");
    (void)ncall;
}

int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "usage: %s OUT.c SHADER.{v,f}.glsl ...\n", argv[0]); return 2; }
    FILE *o = fopen(argv[1], "w"); if (!o) { perror(argv[1]); return 1; }
    fprintf(o, "/* Generated by tools/ngsl_aotgen.c from local, Apple-derived shader sources. Do not commit. */\n"
               "#include <math.h>\n#include \"ngsl.h\"\n#pragma clang diagnostic ignored \"-Wunused-label\"\n\n");
    uint64_t *hs = (uint64_t *)calloc((size_t)argc, sizeof *hs); int nh = 0, skipped = 0;
    for (int i = 2; i < argc; i++) {
        const char *p = argv[i];
        int stage = strstr(p, ".f.") ? NGSL_FRAGMENT : strstr(p, ".v.") ? NGSL_VERTEX : -1;
        char *src = stage < 0 ? NULL : slurp(p);
        if (!src) { fprintf(stderr, "skip %s (no stage or unreadable)\n", p); skipped++; continue; }
        ngsl_shader *s = ngsl_compile(stage, src);
        if (!s || !s->ok || !s->xop) { fprintf(stderr, "skip %s (%s)\n", p, s && !s->ok ? "compile error" : "no fast form"); skipped++; ngsl_free(s); free(src); continue; }
        int dup = 0; for (int k = 0; k < nh; k++) if (hs[k] == s->phash) dup = 1;
        if (!dup) {
            char id[20]; snprintf(id, sizeof id, "%016llx", (unsigned long long)s->phash);
            emit(o, s, id); hs[nh++] = s->phash;
        }
        ngsl_free(s); free(src);
    }
    fprintf(o, "const ngsl_aot_entry ngsl_aot_table[] = {\n");
    for (int k = 0; k < nh; k++) fprintf(o, "  { 0x%016llxULL, aot_%016llx },\n", (unsigned long long)hs[k], (unsigned long long)hs[k]);
    fprintf(o, "  { 0, 0 }\n};\nconst int ngsl_aot_count = %d;\n", nh);
    fclose(o);
    fprintf(stderr, "ngsl_aotgen: %d programs written, %d skipped\n", nh, skipped);
    return 0;
}
