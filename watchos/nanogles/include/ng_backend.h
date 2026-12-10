/* ng_backend.h — NanoGLES internal backend interface.
 *
 * This is NOT an Apple API, not EAGL, and not IOKit ABI. It is the private
 * contract between the NanoGLES frontend (guest bridge + portable core) and one
 * of its backends (host reference / software / MBX). Nothing here is claimed to
 * be a target ABI; the target ABI lives in ng_guestabi.h and is established
 * only from measured evidence.
 *
 * Rules enforced by construction (work order §4.1, §9.1):
 *   - fixed-width types only; no host `long`, no raw pointers on the wire;
 *   - creation returns an owned handle or an explicit failure, never a fake one;
 *   - transport errors and GLES semantic errors are different things:
 *     ng_status describes transport/backend health; GL errors are reported
 *     through GL semantics (glGetError) and are never synthesised from a
 *     transport failure, nor vice versa.
 */
#ifndef NG_BACKEND_H
#define NG_BACKEND_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef uint32_t ng_id;

/* An owned backend. Opaque on purpose: the frontend must not poke at backend
 * internals, so that a guest software backend can exist at all. */
typedef struct ng_backend ng_backend;

/* Transport/back-end result. NG_OK means "the backend performed what you asked";
 * it never means "the GL call was semantically valid". */
typedef enum ng_status {
    NG_OK = 0,
    NG_BAD_ARGUMENT = 1,   /* caller violated this contract                    */
    NG_NO_MEMORY = 2,      /* allocation failed, nothing was retained          */
    NG_UNSUPPORTED = 3,    /* backend does not implement this op (truthful)    */
    NG_IO_ERROR = 4,       /* transport/IO failure, state unknown              */
    NG_LOST = 5,           /* context/connection lost, handles invalid         */
    NG_TIMEOUT = 6,        /* bounded wait expired, never reported as success  */
    NG_PROTOCOL = 7,       /* malformed/unknown wire data, nothing executed    */
    NG_QUOTA = 8           /* engineering cap exceeded, nothing executed       */
} ng_status;

const char *ng_status_name(ng_status s);

/* GLES API flavour. 1 = GLES1 (a backend may truthfully not support it). */
typedef enum ng_api { NG_API_GLES1 = 1, NG_API_GLES2 = 2 } ng_api;

/* ------------------------------------------------------------------------- */
/* Argument model                                                            */
/* ------------------------------------------------------------------------- */
/* One typed argument slot. Interpretation is fixed by the op's row in the
 * catalogue (ng_ops.h), never by the caller. 64-bit so a pointer-sized guest
 * value fits, but an address is never transmitted: bulk bytes travel in the
 * call's blob, and pointers are encoded as byte offsets into it. */
typedef uint64_t ng_arg;

typedef enum ng_argtype {
    NG_A_NONE = 0,
    NG_A_INT,      /* int32, sign-extended from the slot                      */
    NG_A_UINT,     /* uint32                                                  */
    NG_A_ENUM,     /* uint32 GLenum; validated against the op's table         */
    NG_A_FLOAT,    /* binary32 bit pattern preserved exactly in the low 32    */
    NG_A_BOOL,     /* 0 or 1 only                                             */
    NG_A_NAME,     /* uint32 GL name, validated against live objects          */
    NG_A_SIZE,     /* size_t, range-checked before use                        */
    NG_A_BLOB_IN,  /* bulk input bytes: slot = byte length of blob segment    */
    NG_A_STRING    /* GLchar* name: blob holds exactly it, NUL-terminated;
                      slot = length including the NUL. At most one per op and
                      never combined with NG_A_BLOB_IN.                      */
} ng_argtype;

#define NG_MAX_ARGS 12

/* How the op's outcome is delivered. */
typedef enum ng_result_kind {
    NG_R_VOID = 0,     /* state mutation only                                    */
    NG_R_INT,          /* one int32/uint32 written to ng_gl_call.result          */
    NG_R_BYTES         /* bytes written to ng_gl_call.out, bounded by out_cap    */
} ng_result_kind;

/* A single GLES call, fully typed. `blob` carries bulk input bytes (arrays,
 * pixels, index data, name strings). `out`/`out_cap` receive NG_R_BYTES
 * results. Nothing here is a guest pointer. */
typedef struct ng_gl_call {
    uint16_t op;               /* ng_opcode                                      */
    uint8_t argc;              /* meaningful slots in arg[]                      */
    uint8_t flags;
    ng_arg arg[NG_MAX_ARGS];
    const void *blob;          /* bulk input; NULL when the op has none          */
    size_t blob_len;
    void *out;                 /* NG_R_BYTES destination                         */
    size_t out_cap;            /* bytes available at out                         */
    size_t out_written;        /* bytes actually produced (set by the backend)   */
    int32_t result;            /* NG_R_INT result (set by the backend)           */
} ng_gl_call;

typedef struct ng_op_desc {
    uint16_t op;
    const char *name;                       /* GLES2 spelling, for trace/coverage */
    uint8_t argc;
    ng_argtype argt[NG_MAX_ARGS];
    ng_result_kind result;
} ng_op_desc;

/* Every op NanoGLES claims to support. Unknown op -> NG_UNSUPPORTED, nothing
 * executed. This table is the single source of truth for the wire codec, the
 * frontend validator, the host backend switch and API-COVERAGE.md. */
const ng_op_desc *ng_op_lookup(uint16_t op);
size_t ng_op_count(void);
const ng_op_desc *ng_op_at(size_t index);

/* Validate a call against its descriptor without performing it: op known, argc
 * exact, blob bounds, string form, enum membership, output capacity where the
 * op's size is statically known. Returns NG_BAD_ARGUMENT and sets *why to a
 * static string describing the first violation. The wire path and the local
 * path call exactly this. */
ng_status ng_gl_call_validate(const ng_gl_call *call, const char **why);

/* ------------------------------------------------------------------------- */
/* Context lifecycle                                                         */
/* ------------------------------------------------------------------------- */
typedef struct ng_context_desc {
    ng_api api;
    ng_id share_group;        /* 0 = create a new private share group           */
    uint32_t generation;      /* bumped on loss; stale handles must not alias   */
} ng_context_desc;

/* Creates a real backend context. On failure returns != NG_OK and leaves
 * *out_ctx untouched: a handle is never returned unless it is usable. */
ng_status ng_backend_create_context(ng_backend *b, const ng_context_desc *d,
                                    ng_id *out_ctx);
ng_status ng_backend_destroy_context(ng_backend *b, ng_id ctx);

/* Makes `ctx` current on the calling thread; ctx == 0 clears the binding.
 * Backends restricted to one GL thread serialise here, not in the frontend. */
ng_status ng_backend_make_current(ng_backend *b, ng_id ctx);

/* Executes one typed GLES call. Semantic GL errors stay in the context's error
 * state and are reported through glGetError; only transport-level problems come
 * back as ng_status. */
ng_status ng_backend_gl_call(ng_backend *b, ng_id ctx, ng_gl_call *call);

/* ------------------------------------------------------------------------- */
/* Readback (explicitly not the same thing as presentation)                  */
/* ------------------------------------------------------------------------- */
typedef struct ng_readback_desc {
    int32_t x, y;
    uint32_t width, height;
    uint32_t format;        /* GLenum, validated                                   */
    uint32_t type;          /* GLenum, validated                                   */
    uint32_t pack_alignment;
    int32_t origin;         /* 0 = bottom-to-top (GL default), 1 = top-to-bottom    */
    size_t byte_length;     /* capacity of dst                                     */
    void *dst;
} ng_readback_desc;

/* Copies pixels out. The required span is computed from the parameters
 * (rows padded to pack_alignment; trailing padding after the final row is NOT
 * required) and checked against byte_length before dst is touched. */
ng_status ng_backend_read_pixels(ng_backend *b, ng_id ctx,
                                 const ng_readback_desc *d);

/* Presentation is a completed drawable generation, not an arbitrary screen
 * overwrite. Consumers must reject a stale generation instead of showing it. */
typedef void (*ng_present_done_fn)(void *user, ng_id context, uint32_t gen,
                                   ng_status result);

ng_status ng_backend_flush(ng_backend *b, ng_id ctx);
ng_status ng_backend_finish(ng_backend *b, ng_id ctx);

/* Truthful capability introspection. A NULL/"(null)" string is returned when the
 * backend genuinely has no value; it is never filled in with a plausible one. */
const char *ng_backend_name(ng_backend *b);
const char *ng_backend_gl_version(ng_backend *b, ng_id ctx);
const char *ng_backend_gl_vendor(ng_backend *b, ng_id ctx);
const char *ng_backend_gl_renderer(ng_backend *b, ng_id ctx);
const char *ng_backend_glsl_version(ng_backend *b, ng_id ctx);

/* Health probe; NG_LOST is sticky until the session is torn down. */
ng_status ng_backend_health(ng_backend *b);

/* ------------------------------------------------------------------------- */
/* Call flags                                                                */
/* ------------------------------------------------------------------------- */
/* glVertexAttribPointer and glDrawElements take an argument that is either a
 * client pointer (no buffer bound) or a byte offset into the bound buffer. The
 * wire must never carry an address, so the two forms are explicit:
 *
 *   NG_CALL_FLAG_CLIENT_ARRAY   the final BLOB_IN slot is a client array and the
 *                               bytes travel in call->blob; GL receives blob base.
 *   NG_CALL_FLAG_BUFFER_OFFSET  the final BLOB_IN slot is an integer byte offset
 *                               into the currently bound buffer; no blob needed.
 *
 * Any other op ignores these flags. Setting both is invalid. */
enum {
    NG_CALL_FLAG_CLIENT_ARRAY = 1u << 0,
    NG_CALL_FLAG_BUFFER_OFFSET = 1u << 1
};

/* binary32 arguments travel as their exact bit pattern in a 64-bit slot, so a
 * value survives the wire unchanged (work order §9.1). */
#include <string.h>
static inline ng_arg ng_f32(float f) {
    uint32_t u;
    memcpy(&u, &f, sizeof u);
    return (ng_arg)u;
}
static inline float ng_f32_get(ng_arg a) {
    uint32_t u = (uint32_t)a;
    float f;
    memcpy(&f, &u, sizeof f);
    return f;
}

#ifdef __cplusplus
}
#endif
#endif /* NG_BACKEND_H */
