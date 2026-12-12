/* ngsl_cachegen — Mac-side shader precompiler: GLSL sources -> NGSB v1 blob.
 *
 *   ngsl_cachegen [-firmware 13V604] [-fwid HEX32] [-target armv7k] [-toolchain "clang ..."]
 *                 OUT.bin OUT.c SHADER.{v,f}.glsl ...
 *
 * Each source is compiled with the same sw/ngsl.c the guest runs (parse, type check,
 * constant folding, peephole, fast-opcode specialization), so a record holds exactly the
 * program the device would have built. Built with -DNGSL_CONVERTER_SHA (tools/converter_id.sh),
 * the same id the guest is built with.
 *
 * Self-check, per record, before it is written:
 *   1. load it back through ngsl_cache_load_record (the device loader, with its checks);
 *   2. compare every field and array with the freshly compiled shader;
 *   3. run 64 random invocations through the compiled and the loaded shader from identical
 *      register files; every register and the return value must be bit-identical.
 * A source that fails anywhere, or does not compile, is left out: the device compiles it
 * at run time. OUT.c carries the blob as a const array (Apple-derived: keep local). */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ngsl.h"
#include "ngsl_cache.h"

typedef struct { unsigned char sha[32]; unsigned char *rec; uint32_t len; int stage; const char *path; } ent;

static char *slurp(const char *p, size_t *n) {
    FILE *f = fopen(p, "rb"); if (!f) return NULL;
    fseek(f, 0, SEEK_END); long m = ftell(f); fseek(f, 0, SEEK_SET);
    char *b = (char *)malloc((size_t)m + 1); size_t r = fread(b, 1, (size_t)m, f); b[r] = 0; fclose(f); *n = r; return b;
}
static void w32(unsigned char *p, uint32_t v) { p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8); p[2] = (unsigned char)(v >> 16); p[3] = (unsigned char)(v >> 24); }
static uint32_t fnv32(const unsigned char *p, size_t n) { uint32_t h = 2166136261u; for (size_t i = 0; i < n; i++) { h ^= p[i]; h *= 16777619u; } return h; }
static uint32_t al(uint32_t x, uint32_t a) { return (x + a - 1) & ~(a - 1); }

static unsigned char *serialize(const ngsl_shader *s, uint32_t *outlen) {
    uint32_t nv = (uint32_t)(s->nattribs + s->nuniforms + s->nvaryings), ll = (uint32_t)strlen(s->log);
    uint32_t co = NGSB_REC_SIZE, io = al(co + (uint32_t)s->ncode * sizeof(ngsl_ins), 4), vo = al(io + (uint32_t)s->nregs * 4, 4);
    uint32_t xo = vo + nv * (uint32_t)sizeof(ngsl_var), lo = xo + (uint32_t)s->ncode, len = al(lo + ll + 1, 8);
    unsigned char *r = (unsigned char *)calloc(1, len);
    memcpy(r, "NGSP", 4); r[4] = (unsigned char)s->stage; r[5] = 1; r[6] = (unsigned char)s->writes_fragdata; r[7] = (unsigned char)s->uses_discard;
    w32(r + 8, (uint32_t)s->ncode); w32(r + 12, (uint32_t)s->nregs); w32(r + 16, (uint32_t)s->entry);
    r[20] = (unsigned char)s->nattribs; r[22] = (unsigned char)s->nuniforms; r[24] = (unsigned char)s->nvaryings;
    const int bo[7] = { s->pos_off, s->psize_off, s->fragcolor_off, s->fragdata_off, s->fragcoord_off, s->frontfacing_off, s->pointcoord_off };
    for (int i = 0; i < 7; i++) w32(r + 28 + 4 * i, (uint32_t)bo[i]);
    memcpy(r + 56, &s->phash, 8);
    w32(r + 64, co); w32(r + 68, xo); w32(r + 72, io); w32(r + 76, vo); w32(r + 80, lo); w32(r + 84, ll);
    memcpy(r + co, s->code, sizeof(ngsl_ins) * (size_t)s->ncode);   /* ngsl_ins: 4 x u8, 4 x u16 LE, 12 bytes */
    memcpy(r + io, s->init, 4 * (size_t)s->nregs);                  /* IEEE binary32 LE */
    unsigned char *vp = r + vo;
    const ngsl_var *L[3] = { s->attribs, s->uniforms, s->varyings }; int N[3] = { s->nattribs, s->nuniforms, s->nvaryings };
    for (int j = 0; j < 3; j++) for (int i = 0; i < N[j]; i++) {   /* ngsl_var: name[64], 6 x i32/u32 LE, 88 bytes */
        ngsl_var v = L[j][i]; char nm[64] = { 0 }; strncpy(nm, v.name, 63); memcpy(v.name, nm, 64);
        memcpy(vp, &v, sizeof v); vp += sizeof v;
    }
    memcpy(r + xo, s->xop, (size_t)s->ncode);
    memcpy(r + lo, s->log, ll);
    *outlen = len; return r;
}

static uint32_t rng = 777;
static float rnd(void) { rng = rng * 1664525u + 1013904223u; return ((float)(rng >> 8) / 16777216.f) * 4.f - 2.f; }
static void sample(void *u, int unit, int kind, const float *c, float bias, float lod, float out[4]) {
    (void)u; float b = isnan(bias) ? 0.f : bias;
    out[0] = fmodf(fabsf(c[0] * 3.1f + unit), 1.f); out[1] = fmodf(fabsf(c[1] * 2.3f + (kind ? c[2] : 0)), 1.f);
    out[2] = fmodf(fabsf(c[0] * c[1] + b + lod), 1.f); out[3] = 0.5f;
}
static int same_vars(const ngsl_var *a, const ngsl_var *b, int n) {
    for (int i = 0; i < n; i++)
        if (strcmp(a[i].name, b[i].name) || a[i].gltype != b[i].gltype || a[i].count != b[i].count || a[i].off != b[i].off ||
            a[i].esize != b[i].esize || a[i].used != b[i].used || a[i].loc != b[i].loc) return 0;
    return 1;
}
static const char *selfcheck(const ngsl_shader *s, const ngsl_shader *l) {
    if (!l) return "device loader rejected the record";
    if (l->stage != s->stage || l->ok != s->ok || l->ncode != s->ncode || l->nregs != s->nregs || l->entry != s->entry || l->phash != s->phash) return "header mismatch";
    if (memcmp(l->code, s->code, sizeof(ngsl_ins) * (size_t)s->ncode) || memcmp(l->xop, s->xop, (size_t)s->ncode) || memcmp(l->init, s->init, 4 * (size_t)s->nregs)) return "array mismatch";
    if (l->nattribs != s->nattribs || l->nuniforms != s->nuniforms || l->nvaryings != s->nvaryings) return "interface count mismatch";
    if (!same_vars(l->attribs, s->attribs, s->nattribs) || !same_vars(l->uniforms, s->uniforms, s->nuniforms) || !same_vars(l->varyings, s->varyings, s->nvaryings)) return "interface mismatch";
    if (l->pos_off != s->pos_off || l->psize_off != s->psize_off || l->fragcolor_off != s->fragcolor_off || l->fragdata_off != s->fragdata_off ||
        l->fragcoord_off != s->fragcoord_off || l->frontfacing_off != s->frontfacing_off || l->pointcoord_off != s->pointcoord_off ||
        l->writes_fragdata != s->writes_fragdata || l->uses_discard != s->uses_discard || strcmp(l->log, s->log)) return "builtin/log mismatch";
    ngsl_env env = { 0, sample };
    float *A = (float *)malloc(4 * (size_t)s->nregs), *B = (float *)malloc(4 * (size_t)s->nregs);
    const char *why = NULL;
    for (int t = 0; t < 64 && !why; t++) {
        memcpy(A, s->init, 4 * (size_t)s->nregs);
        const ngsl_var *L[3] = { s->attribs, s->uniforms, s->varyings }; int N[3] = { s->nattribs, s->nuniforms, s->nvaryings };
        for (int j = 0; j < 3; j++) for (int i = 0; i < N[j]; i++) for (int k = 0; k < L[j][i].count * L[j][i].esize; k++) A[L[j][i].off + k] = rnd();
        if (s->fragcoord_off >= 0) for (int k = 0; k < 4; k++) A[s->fragcoord_off + k] = rnd() * 100.f;
        if (s->frontfacing_off >= 0) A[s->frontfacing_off] = (float)(t & 1);
        memcpy(B, A, 4 * (size_t)s->nregs);
        int r1 = ngsl_exec(s, A, &env), r2 = ngsl_exec(l, B, &env);
        if (r1 != r2 || memcmp(A, B, 4 * (size_t)s->nregs)) why = "execution differs";
    }
    free(A); free(B);
    return why;
}
static int cmpent(const void *a, const void *b) { return memcmp(((const ent *)a)->sha, ((const ent *)b)->sha, 32); }
static int hexin(const char *h, unsigned char *o, int n) {
    for (int i = 0; i < n; i++) { unsigned v; if (sscanf(h + 2 * i, "%2x", &v) != 1) return 0; o[i] = (unsigned char)v; }
    return 1;
}

int main(int argc, char **argv) {
    const char *fw = "13V604", *target = "armv7k", *tool = "unknown"; unsigned char fwid[16] = { 0 };
    int ai = 1;
    for (; ai + 1 < argc && argv[ai][0] == '-'; ai += 2) {
        if (!strcmp(argv[ai], "-firmware")) fw = argv[ai + 1];
        else if (!strcmp(argv[ai], "-fwid")) { if (!hexin(argv[ai + 1], fwid, 16)) { fprintf(stderr, "bad -fwid\n"); return 2; } }
        else if (!strcmp(argv[ai], "-target")) target = argv[ai + 1];
        else if (!strcmp(argv[ai], "-toolchain")) tool = argv[ai + 1];
        else { fprintf(stderr, "unknown option %s\n", argv[ai]); return 2; }
    }
    if (argc - ai < 3) { fprintf(stderr, "usage: %s [opts] OUT.bin OUT.c SHADER.{v,f}.glsl ...\n", argv[0]); return 2; }
    const char *outbin = argv[ai], *outc = argv[ai + 1];
    const unsigned char *cid = ngsl_converter_id(); int zero = 1; for (int i = 0; i < 32; i++) zero &= cid[i] == 0;
    if (zero) { fprintf(stderr, "built without -DNGSL_CONVERTER_SHA: refusing (the device would reject the blob)\n"); return 2; }
    ngsl_cache_disable = 1;   /* compile for real, never from a cache */
    ent *E = (ent *)calloc((size_t)argc, sizeof *E); int ne = 0, nfail = 0, ndup = 0, nbad = 0;
    for (int i = ai + 2; i < argc; i++) {
        const char *p = argv[i];
        int stage = strstr(p, ".f.") ? NGSL_FRAGMENT : strstr(p, ".v.") ? NGSL_VERTEX : -1;
        size_t n; char *src = stage < 0 ? NULL : slurp(p, &n);
        if (!src) { fprintf(stderr, "skip %s: no stage or unreadable\n", p); nfail++; continue; }
        unsigned char sha[32]; ngsl_sha256(src, strlen(src), sha);
        int dup = 0; for (int k = 0; k < ne; k++) if (!memcmp(E[k].sha, sha, 32)) dup = 1;
        if (dup) { ndup++; free(src); continue; }
        ngsl_shader *s = ngsl_compile(stage, src);
        if (!s || !s->ok || !s->xop) { fprintf(stderr, "runtime-only %s: %s\n", p, s && !s->ok ? "does not compile" : "no fast form"); nfail++; ngsl_free(s); free(src); continue; }
        uint32_t len; unsigned char *rec = serialize(s, &len);
        ngsl_shader *l = ngsl_cache_load_record(rec, len, stage);
        const char *why = selfcheck(s, l);
        if (why) { fprintf(stderr, "EXCLUDED %s: %s\n", p, why); nbad++; free(rec); }
        else { memcpy(E[ne].sha, sha, 32); E[ne].rec = rec; E[ne].len = len; E[ne].stage = stage; E[ne].path = p; ne++; }
        ngsl_free(l); ngsl_free(s); free(src);
    }
    qsort(E, (size_t)ne, sizeof *E, cmpent);
    uint32_t eoff = NGSB_HEADER_SIZE, off = al(eoff + (uint32_t)ne * NGSB_ENTRY_SIZE, 16);
    uint32_t total = off; for (int k = 0; k < ne; k++) total += al(E[k].len, 16);
    unsigned char *b = (unsigned char *)calloc(1, total);
    memcpy(b, "NGSB", 4); b[4] = NGSB_VERSION; b[6] = NGSB_HEADER_SIZE;
    w32(b + 8, total); w32(b + 12, (uint32_t)ne); w32(b + 16, eoff); w32(b + 20, NGSB_ABI_TAG);
    memcpy(b + 24, cid, 32);
    strncpy((char *)b + 56, fw, 15); memcpy(b + 72, fwid, 16); strncpy((char *)b + 88, target, 23);
    w32(b + 112, fnv32((const unsigned char *)tool, strlen(tool)));
    for (int k = 0; k < ne; k++) {
        unsigned char *e = b + eoff + (size_t)k * NGSB_ENTRY_SIZE;
        memcpy(e, E[k].sha, 32); w32(e + 32, off); w32(e + 36, E[k].len); w32(e + 40, fnv32(E[k].rec, E[k].len)); w32(e + 44, (uint32_t)E[k].stage);
        memcpy(b + off, E[k].rec, E[k].len); off += al(E[k].len, 16);
    }
    w32(b + 120, fnv32(b + NGSB_HEADER_SIZE, total - NGSB_HEADER_SIZE));
    w32(b + 116, 0); w32(b + 116, fnv32(b, NGSB_HEADER_SIZE));
    /* final check: the whole blob through the device path */
    if (ngsl_cache_attach(b, total)) { fprintf(stderr, "blob rejected by the loader (reason %d)\n", ngsl_cache_get_stats().reject_reason); return 1; }
    FILE *o = fopen(outbin, "wb"); fwrite(b, 1, total, o); fclose(o);
    o = fopen(outc, "w");
    fprintf(o, "/* Generated by tools/ngsl_cachegen.c (NGSB v%d, %d programs, %u bytes). Apple-derived: keep local. */\n"
               "const unsigned char ngsl_cache_blob[%u] __attribute__((aligned(16))) = {", NGSB_VERSION, ne, total, total);
    for (uint32_t i = 0; i < total; i++) fprintf(o, "%s%u,", i % 24 ? "" : "\n", b[i]);
    fprintf(o, "\n};\nconst unsigned ngsl_cache_blob_len = %u;\n", total);
    fclose(o);
    fprintf(stderr, "ngsl_cachegen: %d records (%u bytes), %d duplicates, %d runtime-only, %d excluded by self-check\n", ne, total, ndup, nfail, nbad);
    return nbad ? 1 : 0;
}
