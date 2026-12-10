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

typedef struct ngsl_shader {
    int stage;
    int ok;
    char *log;                 /* malloc'd, NUL-terminated, never NULL after compile */
    ngsl_ins *code;
    int ncode;
    float *init;               /* nregs floats; constants pre-filled */
    int nregs;
    ngsl_var attribs[NGSL_MAX_IFACE];  int nattribs;   /* VS inputs           */
    ngsl_var uniforms[NGSL_MAX_IFACE]; int nuniforms;
    ngsl_var varyings[NGSL_MAX_IFACE]; int nvaryings;  /* VS out / FS in      */
    int pos_off, psize_off;                          /* VS builtins          */
    int fragcolor_off, fragdata_off, fragcoord_off, frontfacing_off, pointcoord_off;
    int writes_fragdata;
    int uses_discard;
} ngsl_shader;

/* Texture sampling callback, supplied by the GL layer. kind: 0 = 2D (coord s,t),
 * 1 = cube (coord x,y,z). lod_bias is NAN when the call had no bias argument;
 * lod is >= 0 for explicit-LOD calls, otherwise -1. */
typedef struct ngsl_env {
    void *user;
    void (*sample)(void *user, int unit, int kind, const float *coord,
                   float lod_bias, float lod, float out[4]);
} ngsl_env;

/* Compile. Always returns a shader object (check ->ok and ->log). */
ngsl_shader *ngsl_compile(int stage, const char *src);
void ngsl_free(ngsl_shader *s);

/* Execute one invocation over register file R (nregs floats; the caller copies
 * init + uniforms once per draw, inputs per invocation). Returns 0, or 1 when the
 * fragment executed `discard`, or -1 on a VM fault (bad jump/stack). */
int ngsl_exec(const ngsl_shader *s, float *R, const ngsl_env *env);

/* Size of one GL type in floats (GL_FLOAT_MAT3 = 9). 0 for unknown. */
int ngsl_gltype_size(uint32_t gltype);

#ifdef __cplusplus
}
#endif
#endif
