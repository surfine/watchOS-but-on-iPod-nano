/* ngsl.h — NanoGLES GLSL ES 1.00 compiler and virtual machine.
 *
 * A real compiler, not a shape classifier: source -> preprocessor -> single-pass
 * parser/type checker -> linear register code -> interpreter. Every construct it
 * does not implement is a compile error with a message naming the construct; no
 * shader is ever silently simplified (work order §15.2 / ADV §9.1).
 *
 * Arithmetic is IEEE binary32 for every precision qualifier. ints and bools are
 * stored as floats (exact for |i| < 2^24; GLSL ES 1.00 only guarantees 2^16).
 *
 * Portable C99, no libc beyond malloc/free/memcpy/memset/strlen/math, so the
 * same file builds for the host tests and the armv7k guest. */
#ifndef NGSL_H
#define NGSL_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { NGSL_VERTEX = 0, NGSL_FRAGMENT = 1 };

/* One instruction. Operands are register (float) offsets. */
typedef struct ngsl_ins {
    uint8_t op, n, fa, fb;
    uint16_t d, a, b, c;
} ngsl_ins;

/* An interface variable. `gltype` uses the GLES2 enum (GL_FLOAT_VEC4, ...) so
 * glGetActiveUniform/Attrib can answer from it directly. */
typedef struct ngsl_var {
    char name[64];
    uint32_t gltype;
    int count;       /* array length, 1 for non-arrays */
    int off;         /* first register */
    int esize;       /* floats per element (mat4 = 16) */
    int used;        /* statically referenced by the code */
    int loc;         /* layout(location=N) from GL_EXT_separate_shader_objects, else -1 */
} ngsl_var;

#define NGSL_MAX_IFACE 64

struct ngsl_env;
typedef struct ngsl_shader {
    int stage;
    int ok;
    char *log;                 /* malloc'd, NUL-terminated, never NULL after compile */
    ngsl_ins *code;
    int ncode;
    float *init;               /* nregs floats; constants pre-filled */
    int nregs;
    /* P4: exact-size heap arrays (at most NGSL_MAX_IFACE each). Fixed in-struct
     * arrays cost 16.9 KB per shader; 92 Jet/NTK shaders held 1.5 MB that way. */
    ngsl_var *attribs;  int nattribs;   /* VS inputs           */
    ngsl_var *uniforms; int nuniforms;
    ngsl_var *varyings; int nvaryings;  /* VS out / FS in      */
    int pos_off, psize_off;                          /* VS builtins          */
    int fragcolor_off, fragdata_off, fragcoord_off, frontfacing_off, pointcoord_off;
    int writes_fragdata;
    int uses_discard;
    uint8_t *xop;              /* pre-decoded fast opcodes, one per instruction, or NULL */
    int entry;                 /* first instruction the fast loop runs (JMP chain at 0 resolved) */
    uint64_t phash;            /* ngsl_program_hash() of the final code, 0 if not specialized */
    int (*aot)(float *R, const struct ngsl_env *env);   /* Mac-built native code, or NULL */
    int borrowed;              /* code/xop/init/vars/log point into a read-only NGSB blob (ngsl_cache.c) */
} ngsl_shader;

/* Texture sampling callback, supplied by the GL layer. kind: 0 = 2D (coord s,t),
 * 1 = cube (coord x,y,z). lod_bias is NAN when the call had no bias argument;
 * lod is >= 0 for explicit-LOD calls, otherwise -1. */
typedef struct ngsl_env {
    void *user;
    void (*sample)(void *user, int unit, int kind, const float *coord,
                   float lod_bias, float lod, float out[4]);
} ngsl_env;

/* Optional observer, called with every source ngsl_compile receives (guest shader
 * harvest for the AOT build). NULL by default. */
extern void (*ngsl_compile_hook)(int stage, const char *src);

/* Compile. Always returns a shader object (check ->ok and ->log). */
ngsl_shader *ngsl_compile(int stage, const char *src);
void ngsl_free(ngsl_shader *s);

/* Execute one invocation over register file R (nregs floats; the caller copies
 * init + uniforms once per draw, inputs per invocation). Returns 0, or 1 when the
 * fragment executed `discard`, or -1 on a VM fault (bad jump/stack). */
int ngsl_exec(const ngsl_shader *s, float *R, const ngsl_env *env);

/* ---- ahead-of-time code (tools/ngsl_aotgen.c). The generator compiles a shader on
 * the Mac with this same file, then writes C that does exactly what ngsl_exec does for
 * that program (same operations in the same order; rare ops call ngsl_exec_ins). At
 * compile time a shader whose program hash is in ngsl_aot_table gets s->aot, and
 * ngsl_exec calls it. The table is weak and empty unless a generated file is linked. */
typedef struct ngsl_aot_entry { uint64_t hash; int (*fn)(float *R, const struct ngsl_env *env); } ngsl_aot_entry;
extern const ngsl_aot_entry ngsl_aot_table[];
extern const int ngsl_aot_count;
extern int ngsl_aot_disable;          /* nonzero: ignore the table (A/B and tests) */
/* In-target self-check: while ngsl_aot_check > 0, each AOT invocation also runs the
 * interpreter on a copy of R and compares every register and the return value; each
 * check decrements the counter. ngsl_aot_report (optional) hears every result. */
extern int ngsl_aot_check;
extern void (*ngsl_aot_report)(uint64_t hash, int same);
uint64_t ngsl_program_hash(const ngsl_shader *s);
int ngsl_exec_ins(const ngsl_ins *I, float *R, const struct ngsl_env *env);

/* out = vec4 * texture2D(unit, uv): register offsets of the one fragment-program shape the
 * GL layer runs without the VM (ngsl_match_ctex returns 1 and fills m). */
typedef struct ngsl_ctex { int unit, uv, tex, a, b, out; } ngsl_ctex;
int ngsl_match_ctex(const ngsl_shader *s, ngsl_ctex *m);

/* Size of one GL type in floats (GL_FLOAT_MAT3 = 9). 0 for unknown. */
int ngsl_gltype_size(uint32_t gltype);

#ifdef __cplusplus
}
#endif
#endif
