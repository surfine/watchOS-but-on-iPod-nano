/* ngsl_native — ngsl IR -> C, register-promoted form (NB-05 stage 4).
 *
 *   ngsl_native [-wb all|live] [-only PHASH,...] OUT.c SHADER.{v,f}.glsl ...
 *
 * Same contract as tools/ngsl_aotgen.c (upstream, in src): the function runs one invocation
 * over the register file R exactly as ngsl_exec would, the element expressions are copied
 * verbatim from gen1 / the fast loop, the runaway budget and return codes are the same, so the
 * float results are bit-identical (same operations in the same order; clang contracts to FMA
 * only inside one expression, and the expressions are the interpreter's own).
 * What differs from aotgen:
 *   - every register the program touches is a C local (`float rN`), loaded from R once at entry
 *     only if it is read before being written on some path (clang removes the rest);
 *   - registers the program never writes and that are not interface inputs (constants from
 *     init) become float literals (exact hex), so clang can fold them;
 *   - write-back at every exit: `-wb all` stores every register the program writes (R ends up
 *     byte-identical to the interpreter's); `-wb live` stores only the outputs ngl reads
 *     (gl_FragColor / gl_FragData, or gl_Position, gl_PointSize and varyings) plus any written
 *     register that is live on entry (state that survives into the next invocation).
 * ABI (ngsl.h): int fn(float *R, const ngsl_env *env); R = the program's register file with
 * init, uniforms and this invocation's inputs in place; textures via env->sample; returns 0,
 * 1 (discard) or -1 (VM fault). Programs with ops this form does not cover (dynamic indexing
 * LDX/STX, or anything the fast loop runs through gen1 that is not reproduced here) are not
 * emitted: they keep aotgen code or the interpreter.
 * Output links with sw/ngsl.c; the table is ngsl_aot_table, keyed by ngsl_program_hash. */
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
/* gen1's element expressions, verbatim (same table as tools/ngsl_aotgen.c) */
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

/* ---- use/def sets per instruction (register ranges), from gen1's operand reading */
typedef struct { int nu, nd; int u[64], d[16]; } ud;
static void U(ud *x, int r) { if (x->nu < 64) x->u[x->nu++] = r; }
static void D(ud *x, int r) { if (x->nd < 16) x->d[x->nd++] = r; }
/* returns 0 if the instruction is not supported by this form */
static int usedef(const ngsl_ins *I, ud *x) {
    int n = I->n, fa = I->fa, sa = fa & 1, sb = (fa >> 1) & 1, sc = (fa >> 2) & 1;
    memset(x, 0, sizeof *x);
    switch (I->op) {
    case OP_END: case OP_DISCARD: case OP_JMP: case OP_CALL: case OP_RET: return 1;
    case OP_JZ: case OP_JNZ: U(x, I->a); return 1;
    case OP_MOV: if (n < 1 || n > 16) return 0; for (int k = 0; k < n; k++) { U(x, I->a + (sa ? k : 0)); D(x, I->d + k); } return 1;
    case OP_SWZ: if (n < 1 || n > 4) return 0; for (int k = 0; k < n; k++) { U(x, I->a + ((I->c >> (4 * k)) & 15)); D(x, I->d + k); } return 1;
    case OP_CLAMP: case OP_MIX: case OP_SSTEP: if (n < 1 || n > 4) return 0;
        for (int k = 0; k < n; k++) { U(x, I->a + k * sa); U(x, I->b + k * sb); U(x, I->c + k * sc); D(x, I->d + k); } return 1;
    case OP_DOT: case OP_DIST: if (n < 1 || n > 4) return 0; for (int k = 0; k < n; k++) { U(x, I->a + k); U(x, I->b + k); } D(x, I->d); return 1;
    case OP_LEN: if (n < 1 || n > 4) return 0; for (int k = 0; k < n; k++) U(x, I->a + k); D(x, I->d); return 1;
    case OP_NORM: if (n < 1 || n > 4) return 0; for (int k = 0; k < n; k++) { U(x, I->a + k); D(x, I->d + k); } return 1;
    case OP_MATVEC: if (n < 1 || n > 4 || fa < 1 || fa > 4) return 0;
        for (int k = 0; k < fa; k++) { U(x, I->b + k); for (int r = 0; r < n; r++) U(x, I->a + k * n + r); }
        for (int r = 0; r < n; r++) D(x, I->d + r); return 1;
    case OP_VECMAT: if (n < 1 || n > 4 || fa < 1 || fa > 4) return 0;
        for (int r = 0; r < fa; r++) { U(x, I->a + r); for (int col = 0; col < n; col++) U(x, I->b + col * fa + r); }
        for (int col = 0; col < n; col++) D(x, I->d + col); return 1;
    case OP_TEX2D: case OP_TEXCUBE:
        U(x, I->a); for (int k = 0; k < (I->op == OP_TEX2D ? 2 : 3); k++) U(x, I->b + k);
        if (fa == 1 || fa == 2) U(x, I->c); else if (fa) return 0;
        for (int k = 0; k < 4; k++) D(x, I->d + k); return 1;
    default:
        if (binop(I->op)) { if (n < 1 || n > 4) return 0; for (int k = 0; k < n; k++) { U(x, I->a + k * sa); U(x, I->b + k * sb); D(x, I->d + k); } return 1; }
        if (unop(I->op)) { if (n < 1 || n > 4) return 0; for (int k = 0; k < n; k++) { U(x, I->a + k * sa); D(x, I->d + k); } return 1; }
        return 0;
    }
}

static int nregs; static unsigned char *isW, *isR, *isIn, *isOut, *liveIn;
static const float *g_init;
/* operand text: a register the program writes or that is an input -> local; else literal */
static const char *V(int r) {
    static char buf[8][48]; static int k; char *b = buf[k++ & 7];
    if (isW[r] || isIn[r]) snprintf(b, 48, "r%d", r);
    else { float f = g_init[r]; snprintf(b, 48, "%a" "f", (double)f); if (f != f) snprintf(b, 48, "R[%d]", r); }
    return b;
}

static void wb(FILE *o, int all) {
    for (int r = 0; r < nregs; r++) if (isW[r] && (all || isOut[r] || liveIn[r])) fprintf(o, " R[%d] = r%d;", r, r);
}
static void jump(FILE *o, int i, int c, int all) {
    if (c < i + 1) { fprintf(o, "if ((budget -= %d) < 0) {", i + 1 - c); wb(o, all); fprintf(o, " return -1; } "); }
    fprintf(o, "goto L%d;", c);
}

static int emit(FILE *o, const ngsl_shader *s, const char *id, int all) {
    const ngsl_ins *C = s->code; int nc = s->ncode;
    nregs = s->nregs; g_init = s->init;
    isW = calloc(nregs, 1); isR = calloc(nregs, 1); isIn = calloc(nregs, 1); isOut = calloc(nregs, 1); liveIn = calloc(nregs, 1);
    ud *X = calloc(nc, sizeof *X);
    int hascall = 0;
    for (int i = 0; i < nc; i++) {
        if (!usedef(&C[i], &X[i])) { fprintf(stderr, "  %s: op %d at %d not covered\n", id, C[i].op, i); return 0; }
        for (int k = 0; k < X[i].nu; k++) { if (X[i].u[k] >= nregs) return 0; isR[X[i].u[k]] = 1; }
        for (int k = 0; k < X[i].nd; k++) { if (X[i].d[k] >= nregs) return 0; isW[X[i].d[k]] = 1; }
        if (C[i].op == OP_CALL) hascall = 1;
    }
    /* inputs: uniforms, attributes, varyings (FS), builtin inputs; outputs ngl reads */
    const ngsl_var *L[3] = { s->attribs, s->uniforms, s->varyings }; int N[3] = { s->nattribs, s->nuniforms, s->nvaryings };
    for (int j = 0; j < 3; j++) for (int i = 0; i < N[j]; i++) for (int k = 0; k < L[j][i].count * L[j][i].esize; k++) {
        int r = L[j][i].off + k; if (r >= nregs) continue;
        if (j < 2 || s->stage == NGSL_FRAGMENT) isIn[r] = 1; else isOut[r] = 1;
    }
    int bi[3] = { s->fragcoord_off, s->frontfacing_off, s->pointcoord_off }, bw[3] = { 4, 1, 2 };
    for (int j = 0; j < 3; j++) if (bi[j] >= 0) for (int k = 0; k < bw[j]; k++) isIn[bi[j] + k] = 1;
    int bo[4] = { s->fragcolor_off, s->fragdata_off, s->pos_off, s->psize_off }, ow[4] = { 4, 4, 4, 1 };
    for (int j = 0; j < 4; j++) if (bo[j] >= 0) for (int k = 0; k < ow[j]; k++) isOut[bo[j] + k] = 1;
    /* live-in at entry: backward dataflow over the CFG (bitsets of nregs) */
    if (!all) {
        if (hascall) all = 1;   /* CALL/RET: keep the full write-back, no interprocedural liveness here */
        else {
            int W = (nregs + 63) / 64;
            unsigned long long *in = calloc((size_t)nc * W, 8), *out = calloc(W, 8);
            for (int ch = 1; ch; ) {
                ch = 0;
                for (int i = nc - 1; i >= 0; i--) {
                    memset(out, 0, W * 8);
                    int op = C[i].op, succ[2] = { -1, -1 };
                    if (op == OP_JMP) succ[0] = C[i].c;
                    else if (op == OP_JZ || op == OP_JNZ) { succ[0] = C[i].c; succ[1] = i + 1; }
                    else if (op != OP_END && op != OP_DISCARD && op != OP_RET) succ[0] = i + 1;
                    if (op == OP_END || op == OP_DISCARD)   /* exits read the outputs */
                        for (int r = 0; r < nregs; r++) if (isOut[r]) out[r / 64] |= 1ULL << (r % 64);
                    for (int k = 0; k < 2; k++) if (succ[k] >= 0 && succ[k] < nc) for (int w = 0; w < W; w++) out[w] |= in[(size_t)succ[k] * W + w];
                    for (int k = 0; k < X[i].nd; k++) { int r = X[i].d[k]; out[r / 64] &= ~(1ULL << (r % 64)); }
                    for (int k = 0; k < X[i].nu; k++) { int r = X[i].u[k]; out[r / 64] |= 1ULL << (r % 64); }
                    for (int w = 0; w < W; w++) if (in[(size_t)i * W + w] != out[w]) { in[(size_t)i * W + w] = out[w]; ch = 1; }
                }
            }
            for (int r = 0; r < nregs; r++) if (in[(size_t)s->entry * W + r / 64] >> (r % 64) & 1) liveIn[r] = 1;
            free(in); free(out);
        }
    }
    fprintf(o, "/* program %s: %d instructions, %d registers, write-back %s */\n", id, nc, nregs, all ? "all" : "live");
    fprintf(o, "static int nat_%s(float *restrict R, const ngsl_env *env) {\n"
               "    long budget = 4000000; int sp = 0, stack[64]; (void)sp; (void)stack; (void)budget; (void)env;\n", id);
    /* locals: load from R what may be read before written (or everything read, if not analysed) */
    for (int r = 0; r < nregs; r++) if (isW[r] || isIn[r]) {
        if (isR[r] || isIn[r] || (isW[r] && !isOut[r] && 0)) fprintf(o, "    float r%d = R[%d];\n", r, r);
        else fprintf(o, "    float r%d = R[%d];\n", r, r);   /* written only: initial value kept so write-back of an unexecuted path stays exact */
    }
    fprintf(o, "    goto L%d;\n", s->entry);
    for (int i = 0; i < nc; i++) {
        const ngsl_ins *I = &C[i];
        int n = I->n, fa = I->fa, sa = fa & 1, sb = (fa >> 1) & 1, sc = (fa >> 2) & 1, d = I->d, a = I->a, b = I->b, c = I->c;
        fprintf(o, "L%d: ", i);
        switch (I->op) {
        case OP_END: fprintf(o, "{"); wb(o, all); fprintf(o, " return 0; }\n"); continue;
        case OP_DISCARD: fprintf(o, "{"); wb(o, all); fprintf(o, " return 1; }\n"); continue;
        case OP_JMP: jump(o, i, c, all); fprintf(o, "\n"); continue;
        case OP_JZ: fprintf(o, "if (%s == 0.f) { ", V(a)); jump(o, i, c, all); fprintf(o, " }\n"); continue;
        case OP_JNZ: fprintf(o, "if (%s != 0.f) { ", V(a)); jump(o, i, c, all); fprintf(o, " }\n"); continue;
        case OP_CALL: fprintf(o, "if (sp >= 64 || --budget < 0) {"); wb(o, all); fprintf(o, " return -1; } stack[sp++] = %d; goto L%d;\n", i + 1, c); continue;
        case OP_RET:
            fprintf(o, "if (sp <= 0) {"); wb(o, all); fprintf(o, " return -1; } switch (stack[--sp]) {");
            for (int j = 0; j < nc; j++) if (C[j].op == OP_CALL) fprintf(o, " case %d: goto L%d;", j + 1, j + 1);
            fprintf(o, " }"); wb(o, all); fprintf(o, " return -1;\n"); continue;
        case OP_MOV:
            fprintf(o, "{");
            for (int k = 0; k < n; k++) fprintf(o, " float t%d = %s;", k, V(a + (sa ? k : 0)));
            for (int k = 0; k < n; k++) fprintf(o, " r%d = t%d;", d + k, k);
            fprintf(o, " }\n"); continue;
        case OP_SWZ:
            fprintf(o, "{");
            for (int k = 0; k < n; k++) fprintf(o, " float t%d = %s;", k, V(a + ((c >> (4 * k)) & 15)));
            for (int k = 0; k < n; k++) fprintf(o, " r%d = t%d;", d + k, k);
            fprintf(o, " }\n"); continue;
        case OP_CLAMP: fprintf(o, "{");
            for (int k = 0; k < n; k++) fprintf(o, " { float x = %s, lo = %s, hi = %s; r%d = x < lo ? lo : x > hi ? hi : x; }", V(a + k * sa), V(b + k * sb), V(c + k * sc), d + k);
            fprintf(o, " }\n"); continue;
        case OP_MIX: fprintf(o, "{");
            for (int k = 0; k < n; k++) fprintf(o, " { float x = %s, y = %s, t = %s; r%d = x * (1.f - t) + y * t; }", V(a + k * sa), V(b + k * sb), V(c + k * sc), d + k);
            fprintf(o, " }\n"); continue;
        case OP_SSTEP: fprintf(o, "{");
            for (int k = 0; k < n; k++) fprintf(o, " { float e0 = %s, e1 = %s, x = %s; float t = (x - e0) / (e1 - e0); t = t < 0 ? 0 : t > 1 ? 1 : t; r%d = t * t * (3.f - 2.f * t); }", V(a + k * sa), V(b + k * sb), V(c + k * sc), d + k);
            fprintf(o, " }\n"); continue;
        case OP_DOT: fprintf(o, "{ float s2 = 0;");
            for (int k = 0; k < n; k++) fprintf(o, " s2 += %s * %s;", V(a + k), V(b + k));
            fprintf(o, " r%d = s2; }\n", d); continue;
        case OP_LEN: fprintf(o, "{ float s2 = 0;");
            for (int k = 0; k < n; k++) fprintf(o, " s2 += %s * %s;", V(a + k), V(a + k));
            fprintf(o, " r%d = sqrtf(s2); }\n", d); continue;
        case OP_DIST: fprintf(o, "{ float s2 = 0;");
            for (int k = 0; k < n; k++) fprintf(o, " { float t = %s - %s; s2 += t * t; }", V(a + k), V(b + k));
            fprintf(o, " r%d = sqrtf(s2); }\n", d); continue;
        case OP_NORM: fprintf(o, "{ float s2 = 0;");
            for (int k = 0; k < n; k++) fprintf(o, " s2 += %s * %s;", V(a + k), V(a + k));
            fprintf(o, " float kk = 1.f / sqrtf(s2);");
            for (int k = 0; k < n; k++) fprintf(o, " r%d = %s * kk;", d + k, V(a + k));   /* gen1: d[i] = a[i] * k in order */
            fprintf(o, " }\n"); continue;
        case OP_MATVEC: fprintf(o, "{ float t[4];");
            for (int r = 0; r < n; r++) { fprintf(o, " { float s2 = 0;"); for (int k = 0; k < fa; k++) fprintf(o, " s2 += %s * %s;", V(a + k * n + r), V(b + k)); fprintf(o, " t[%d] = s2; }", r); }
            for (int r = 0; r < n; r++) fprintf(o, " r%d = t[%d];", d + r, r);
            fprintf(o, " }\n"); continue;
        case OP_VECMAT: fprintf(o, "{ float t[4];");
            for (int col = 0; col < n; col++) { fprintf(o, " { float s2 = 0;"); for (int r = 0; r < fa; r++) fprintf(o, " s2 += %s * %s;", V(a + r), V(b + col * fa + r)); fprintf(o, " t[%d] = s2; }", col); }
            for (int col = 0; col < n; col++) fprintf(o, " r%d = t[%d];", d + col, col);
            fprintf(o, " }\n"); continue;
        case OP_TEX2D: case OP_TEXCUBE: {
            int cube = I->op == OP_TEXCUBE;
            fprintf(o, "{ float out[4] = { 0, 0, 0, 1 }; float bias = NAN, lod = -1.f; float cc[3] = { %s, %s, %s };", V(b), V(b + 1), cube ? V(b + 2) : "0");
            if (fa == 1) fprintf(o, " bias = %s;", V(c)); else if (fa == 2) fprintf(o, " lod = %s;", V(c));
            fprintf(o, " if (env && env->sample) env->sample(env->user, (int)%s, %d, cc, bias, lod, out);", V(a), cube);
            fprintf(o, " r%d = out[0]; r%d = out[1]; r%d = out[2]; r%d = out[3]; }\n", d, d + 1, d + 2, d + 3);
            continue;
        }
        default: {
            const char *bin = binop(I->op), *un = unop(I->op);
            fprintf(o, "{");
            /* gen1 stores element k before reading the operands of element k+1: same order here */
            for (int k = 0; k < n; k++) {
                if (bin) fprintf(o, " { float x = %s, y = %s; r%d = (%s); }", V(a + k * sa), V(b + k * sb), d + k, bin);
                else fprintf(o, " { float x = %s; r%d = (%s); }", V(a + k * sa), d + k, un);
            }
            fprintf(o, " }\n");
            continue;
        }
        }
    }
    fprintf(o, "}\n\n");
    free(isW); free(isR); free(isIn); free(isOut); free(liveIn); free(X);
    return 1;
}

static char *slurp(const char *p) {
    FILE *f = fopen(p, "rb"); if (!f) return NULL;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    char *b = malloc((size_t)n + 1); size_t r = fread(b, 1, (size_t)n, f); b[r] = 0; fclose(f); return b;
}

int main(int argc, char **argv) {
    int ai = 1, all = 1; const char *only = NULL;
    for (; ai + 1 < argc && argv[ai][0] == '-'; ai += 2) {
        if (!strcmp(argv[ai], "-wb")) all = strcmp(argv[ai + 1], "live") != 0;
        else if (!strcmp(argv[ai], "-only")) only = argv[ai + 1];
    }
    if (argc - ai < 2) { fprintf(stderr, "usage: %s [-wb all|live] [-only H,...] OUT.c SHADER...\n", argv[0]); return 2; }
    FILE *o = fopen(argv[ai], "w");
    fprintf(o, "/* Generated by tools/ngsl_native.c (register-promoted, write-back %s). Apple-derived: keep local. */\n"
               "#include <math.h>\n#include \"ngsl.h\"\n#pragma clang fp contract(off)   /* same as sw/ngsl.c: no FMA fusion on any target */\n#pragma clang diagnostic ignored \"-Wunused-label\"\n#pragma clang diagnostic ignored \"-Wunused-variable\"\n"
               "#pragma clang diagnostic ignored \"-Wunused-but-set-variable\"\n\n", all ? "all" : "live");
    unsigned long long hs[512]; int nh = 0, skip = 0;
    for (int i = ai + 1; i < argc; i++) {
        int stage = strstr(argv[i], ".f.") ? NGSL_FRAGMENT : NGSL_VERTEX;
        char *src = slurp(argv[i]); if (!src) continue;
        ngsl_shader *s = ngsl_compile(stage, src);
        if (s->ok && s->xop) {
            char id[20]; snprintf(id, sizeof id, "%016llx", (unsigned long long)s->phash);
            int dup = 0; for (int k = 0; k < nh; k++) dup |= hs[k] == s->phash;
            if (!dup && (!only || strstr(only, id))) {
                if (emit(o, s, id, all)) hs[nh++] = s->phash; else skip++;
            }
        }
        ngsl_free(s); free(src);
    }
    fprintf(o, "const ngsl_aot_entry ngsl_aot_table[] = {\n");
    for (int k = 0; k < nh; k++) fprintf(o, "  { 0x%016llxULL, nat_%016llx },\n", hs[k], hs[k]);
    fprintf(o, "  { 0, 0 }\n};\nconst int ngsl_aot_count = %d;\n", nh);
    fclose(o);
    fprintf(stderr, "ngsl_native: %d programs, %d not covered (keep aotgen/interpreter)\n", nh, skip);
    return 0;
}
