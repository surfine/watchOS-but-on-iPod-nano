/* ng_glsl.h — GLSL ES 1.00 subset: lexer, parser, and program-shape classifier.
 *
 * Why a parser instead of string matching: work order §16.2 requires pattern
 * classification on a "canonical AST/IR hash, not loose string match", and §15.2
 * forbids "regex pretending to compile". So this front end really tokenises,
 * really parses, and reports real errors with positions. Anything it cannot parse
 * is refused with a message, never silently accepted.
 *
 * Scope: enough of GLSL ES 1.00 to (a) validate the synthetic fixtures, and
 * (b) recognise two whole-program shapes exactly — a solid uniform colour and a
 * texture sampled and multiplied by a uniform tint. Everything else is
 * NG_UNSUPPORTED. This is an interface/shape analyser, NOT a shader compiler:
 * there is no code generation and no general evaluation yet.
 */
#ifndef NG_GLSL_H
#define NG_GLSL_H

#include <stddef.h>
#include <stdint.h>

#include "ng_backend.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NG_GLSL_MAX_ERROR 192

typedef enum ng_glsl_type {
    NG_TYPE_NONE = 0,
    NG_TYPE_VOID,
    NG_TYPE_FLOAT,
    NG_TYPE_INT,
    NG_TYPE_BOOL,
    NG_TYPE_VEC2,
    NG_TYPE_VEC3,
    NG_TYPE_VEC4,
    NG_TYPE_MAT4,
    NG_TYPE_SAMPLER2D
} ng_glsl_type;

const char *ng_glsl_type_name(ng_glsl_type t);

typedef struct ng_glsl_decl {
    ng_glsl_type type;
    int qualifier;        /* 0 = local/none, 1 = attribute, 2 = uniform, 3 = varying */
    char name[32];
} ng_glsl_decl;

/* Whole-program shapes this build can actually execute. */
typedef enum ng_glsl_shape {
    NG_SHAPE_UNKNOWN = 0,
    NG_SHAPE_SOLID_COLOR,     /* vertex: pos from attribute; fragment: u_color      */
    NG_SHAPE_TEX_TIMES_TINT   /* vertex: pos+uv; fragment: texture2D(u_tex,v_uv)*u_tint */
} ng_glsl_shape;

typedef struct ng_glsl_program {
    ng_glsl_shape shape;
    /* interface, sorted by declaration order */
    ng_glsl_decl decl[32];
    int ndecl;
    /* what the recognised shape needs */
    int has_position_attr;
    int has_tint_uniform;
    int has_color_uniform;
    int has_sampler_uniform;
    int has_varying_uv;
} ng_glsl_program;

/* Parses and classifies one vertex + one fragment source.
 * On failure returns NG_BAD_ARGUMENT and writes a human-readable, position-bearing
 * message into `log` (truncated to `log_cap`). The log is always NUL-terminated
 * when log_cap > 0. */
ng_status ng_glsl_analyse(const char *vs_src, size_t vs_len,
                          const char *fs_src, size_t fs_len,
                          ng_glsl_program *out,
                          char *log, size_t log_cap);

/* Parses a single source and reports only whether it is syntactically acceptable.
 * Used by glCompileShader so a client can ask about one stage. */
ng_status ng_glsl_check(const char *src, size_t len, char *log, size_t log_cap);

#ifdef __cplusplus
}
#endif
#endif /* NG_GLSL_H */
