/* ng_host.m — NanoGLES host reference backend over a real EAGL/GLES2 stack.
 *
 * This backend does not emulate GL. It asks a genuine GLES2 implementation to
 * compile, link, rasterise and read back, and reports exactly what that
 * implementation said. Its purpose (work order NG-02) is to be the correctness
 * oracle: shader status, info logs, object names and pixels are real.
 *
 * Consequently there is no fallback, no "best effort" and no synthesised
 * success anywhere in this file: if the real stack refuses, the refusal is
 * returned or is left in the GL error state for the caller's glGetError.
 */
#import <OpenGLES/EAGL.h>
#import <OpenGLES/ES2/gl.h>

#include <stdlib.h>
#include <string.h>

#include "ng_backend.h"
#include "ng_checked.h"
#include "ng_ops.h"

#define NG_HOST_MAX_CONTEXTS 8

typedef struct {
    int used;
    ng_id id;
    EAGLContext *obj;
    uint32_t generation;
    int lost;
} ng_ctx_slot;

struct ng_backend {
    const char *name;
    ng_ctx_slot ctx[NG_HOST_MAX_CONTEXTS];
    ng_id next_id;
    ng_status health;
};

/* Argument helpers. Slots are 64-bit and typed by the op catalogue. */
#define A(i) (call->arg[i])
#define A_I(i) ((GLint)(int64_t)A(i))
#define A_U(i) ((GLuint)(uint32_t)A(i))
#define A_F(i) (ng_f32_get(A(i)))
#define A_B(i) ((GLboolean)(A(i) ? GL_TRUE : GL_FALSE))
#define A_SZ(i) ((size_t)A(i))

static ng_ctx_slot *slot_of(ng_backend *b, ng_id id) {
    for (int i = 0; i < NG_HOST_MAX_CONTEXTS; i++)
        if (b->ctx[i].used && b->ctx[i].id == id) return &b->ctx[i];
    return NULL;
}

ng_backend *ng_host_create(void) {
    ng_backend *b = (ng_backend *)calloc(1, sizeof *b);
    if (!b) return NULL;
    b->name = "host-egl-gles2";
    b->next_id = 1;
    b->health = NG_OK;
    return b;
}

void ng_host_destroy(ng_backend *b) {
    if (!b) return;
    for (int i = 0; i < NG_HOST_MAX_CONTEXTS; i++) {
        if (!b->ctx[i].used) continue;
        if ([EAGLContext currentContext] == b->ctx[i].obj) [EAGLContext setCurrentContext:nil];
        b->ctx[i].obj = nil;
        b->ctx[i].used = 0;
    }
    free(b);
}

ng_status ng_backend_create_context(ng_backend *b, const ng_context_desc *d, ng_id *out_ctx) {
    if (!b || !d || !out_ctx) return NG_BAD_ARGUMENT;
    int free_slot = -1;
    for (int i = 0; i < NG_HOST_MAX_CONTEXTS; i++)
        if (!b->ctx[i].used) { free_slot = i; break; }
    if (free_slot < 0) return NG_QUOTA;

    EAGLRenderingAPI api;
    switch (d->api) {
        case NG_API_GLES1: api = kEAGLRenderingAPIOpenGLES1; break;
        case NG_API_GLES2: api = kEAGLRenderingAPIOpenGLES2; break;
        default: return NG_BAD_ARGUMENT;
    }
    /* A share group cannot be faked: share_group is accepted only as 0 (new
     * group) until verified share-group semantics are wired in. Claiming to
     * share without sharing would be a lie the tests could not see. */
    if (d->share_group != 0) return NG_UNSUPPORTED;

    EAGLContext *obj = [[EAGLContext alloc] initWithAPI:api];
    if (!obj) return NG_UNSUPPORTED;   /* the target stack refused this API */

    ng_ctx_slot *s = &b->ctx[free_slot];
    s->used = 1;
    s->id = b->next_id++;
    s->obj = obj;
    s->generation = d->generation ? d->generation : 1;
    s->lost = 0;
    *out_ctx = s->id;
    return NG_OK;
}

ng_status ng_backend_destroy_context(ng_backend *b, ng_id id) {
    if (!b) return NG_BAD_ARGUMENT;
    ng_ctx_slot *s = slot_of(b, id);
    if (!s) return NG_OK;             /* destroying an unknown id is a no-op */
    if ([EAGLContext currentContext] == s->obj) [EAGLContext setCurrentContext:nil];
    s->obj = nil;
    s->used = 0;
    return NG_OK;
}

ng_status ng_backend_make_current(ng_backend *b, ng_id id) {
    if (!b) return NG_BAD_ARGUMENT;
    if (id == 0) return [EAGLContext setCurrentContext:nil] ? NG_OK : NG_IO_ERROR;
    ng_ctx_slot *s = slot_of(b, id);
    if (!s) return NG_BAD_ARGUMENT;
    if (s->lost) return NG_LOST;
    if ([EAGLContext setCurrentContext:s->obj]) return NG_OK;
    s->lost = 1;
    b->health = NG_LOST;
    return NG_LOST;
}

/* ---- queries ------------------------------------------------------------ */

/* Scalar pnames that this backend can answer honestly. Anything not listed is
 * refused rather than guessed. */
static int get_int_scalar(GLenum pname, GLint *out) {
    switch (pname) {
        case GL_MAX_TEXTURE_SIZE: case GL_MAX_CUBE_MAP_TEXTURE_SIZE:
        case GL_MAX_RENDERBUFFER_SIZE: case GL_MAX_VERTEX_ATTRIBS:
        case GL_MAX_VERTEX_UNIFORM_VECTORS: case GL_MAX_VARYING_VECTORS:
        case GL_MAX_FRAGMENT_UNIFORM_VECTORS: case GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS:
        case GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS: case GL_MAX_TEXTURE_IMAGE_UNITS:
        case GL_ACTIVE_TEXTURE: case GL_ARRAY_BUFFER_BINDING:
        case GL_ELEMENT_ARRAY_BUFFER_BINDING: case GL_FRAMEBUFFER_BINDING:
        case GL_RENDERBUFFER_BINDING: case GL_CURRENT_PROGRAM:
        case GL_TEXTURE_BINDING_2D: case GL_TEXTURE_BINDING_CUBE_MAP:
        case GL_PACK_ALIGNMENT: case GL_UNPACK_ALIGNMENT:
        case GL_SUBPIXEL_BITS: case GL_RED_BITS: case GL_GREEN_BITS:
        case GL_BLUE_BITS: case GL_ALPHA_BITS: case GL_DEPTH_BITS:
        case GL_STENCIL_BITS: case GL_IMPLEMENTATION_COLOR_READ_FORMAT:
        case GL_IMPLEMENTATION_COLOR_READ_TYPE: case GL_STENCIL_BACK_FUNC:
        case GL_STENCIL_BACK_FAIL: case GL_STENCIL_BACK_PASS_DEPTH_FAIL:
        case GL_STENCIL_BACK_PASS_DEPTH_PASS: case GL_STENCIL_BACK_REF:
        case GL_STENCIL_BACK_VALUE_MASK: case GL_STENCIL_BACK_WRITEMASK:
        case GL_SAMPLE_BUFFERS: case GL_SAMPLES:
            glGetIntegerv(pname, out);
            return 1;
        default: return 0;
    }
}

static int get_int_multi(GLenum pname, GLint *out, int *count) {
    switch (pname) {
        case GL_VIEWPORT: case GL_SCISSOR_BOX: *count = 4; break;
        case GL_MAX_VIEWPORT_DIMS: *count = 2; break;
        case GL_COLOR_CLEAR_VALUE: case GL_COLOR_WRITEMASK: *count = 4; break;
        case GL_DEPTH_RANGE: case GL_ALIASED_LINE_WIDTH_RANGE:
        case GL_ALIASED_POINT_SIZE_RANGE: *count = 2; break;
        default: return 0;
    }
    glGetIntegerv(pname, out);
    return 1;
}

static int get_float_multi(GLenum pname, GLfloat *out, int *count) {
    switch (pname) {
        case GL_COLOR_CLEAR_VALUE: case GL_COLOR_WRITEMASK: case GL_BLEND_COLOR:
            *count = 4; break;
        case GL_DEPTH_RANGE: case GL_ALIASED_LINE_WIDTH_RANGE:
        case GL_ALIASED_POINT_SIZE_RANGE: *count = 2; break;
        case GL_LINE_WIDTH: case GL_POLYGON_OFFSET_FACTOR:
        case GL_POLYGON_OFFSET_UNITS: case GL_SAMPLE_COVERAGE_VALUE: *count = 1; break;
        default: return 0;
    }
    glGetFloatv(pname, out);
    return 1;
}

/* ---- the call dispatch -------------------------------------------------- */

ng_status ng_backend_gl_call(ng_backend *b, ng_id ctx, ng_gl_call *call) {
    if (!b || !call) return NG_BAD_ARGUMENT;
    ng_ctx_slot *s = slot_of(b, ctx);
    if (!s) return NG_BAD_ARGUMENT;
    if (s->lost) return NG_LOST;
    const ng_op_desc *d = ng_op_lookup(call->op);
    if (!d) return NG_UNSUPPORTED;
    const char *why = NULL;
    ng_status vs = ng_gl_call_validate(call, &why);
    if (vs != NG_OK) return vs;
    /* Executing against a context the caller did not make current would put the
     * result in the wrong context. That is a frontend contract violation. */
    if ([EAGLContext currentContext] != s->obj) return NG_BAD_ARGUMENT;

    call->out_written = 0;
    call->result = 0;
    ng_op_count_hit(call->op);

    switch (call->op) {
        /* --- A --- */
        case NG_OP_GET_ERROR: call->result = (int32_t)glGetError(); break;
        case NG_OP_IS_ENABLED: call->result = glIsEnabled(A_U(0)); break;
        case NG_OP_GET_SHADER_PRECISION_FORMAT: {
            /* Answered by the real implementation, not by us: whatever it reports is
             * what its compiler actually uses. Layout: three int32 =
             * range[0], range[1], precision[0]. */
            if (call->out_cap < 3 * sizeof(GLint)) return NG_BAD_ARGUMENT;
            GLint range[2] = {0, 0}, precision = 0;
            glGetShaderPrecisionFormat(A_U(0), A_U(1), range, &precision);
            GLint v[3] = {range[0], range[1], precision};
            if (v[0] == 0 && v[1] == 0 && precision == 0) {
                /* GL answers 0/0/0 for a type that does not apply. Pass that through
                 * rather than inventing a value. */
            }
            memcpy(call->out, v, sizeof v);
            call->out_written = sizeof v;
            break;
        }
        case NG_OP_GET_INTEGERV: {
            GLint v[16];
            int n = 0;
            if (get_int_scalar(A_U(0), v)) n = 1;
            else if (!get_int_multi(A_U(0), v, &n)) return NG_UNSUPPORTED;
            size_t need = (size_t)n * sizeof(GLint);
            if (call->out_cap < need) return NG_BAD_ARGUMENT;
            memcpy(call->out, v, need);
            call->out_written = need;
            break;
        }
        case NG_OP_GET_FLOATV: {
            GLfloat v[16];
            int n = 0;
            if (!get_float_multi(A_U(0), v, &n)) return NG_UNSUPPORTED;
            size_t need = (size_t)n * sizeof(GLfloat);
            if (call->out_cap < need) return NG_BAD_ARGUMENT;
            memcpy(call->out, v, need);
            call->out_written = need;
            break;
        }
        /* --- B --- */
        case NG_OP_CREATE_SHADER: call->result = (int32_t)glCreateShader(A_U(0)); break;
        case NG_OP_DELETE_SHADER: glDeleteShader(A_U(0)); break;
        case NG_OP_SHADER_SOURCE: {
            /* The blob is one NUL-terminated source; reject a non-terminated one
             * instead of letting GL read past it. */
            if (call->blob_len == 0 || ((const char *)call->blob)[call->blob_len - 1] != 0)
                return NG_BAD_ARGUMENT;
            const GLchar *src = (const GLchar *)call->blob;
            glShaderSource(A_U(0), 1, &src, NULL);
            break;
        }
        case NG_OP_COMPILE_SHADER: glCompileShader(A_U(0)); break;
        case NG_OP_GET_SHADER_IV: {
            GLint v = 0;
            glGetShaderiv(A_U(0), A_U(1), &v);
            memcpy(call->out, &v, sizeof v);
            call->out_written = sizeof v;
            break;
        }
        case NG_OP_GET_SHADER_INFO_LOG:
        case NG_OP_GET_PROGRAM_INFO_LOG: {
            GLsizei n = 0;
            char *dst = (char *)call->out;
            GLsizei cap = (GLsizei)(call->out_cap > 0x7fffffff ? 0x7fffffff : call->out_cap);
            if (call->op == NG_OP_GET_SHADER_INFO_LOG)
                glGetShaderInfoLog(A_U(0), cap, &n, dst);
            else
                glGetProgramInfoLog(A_U(0), cap, &n, dst);
            call->out_written = (size_t)(n > 0 ? n : 0);
            break;
        }
        case NG_OP_CREATE_PROGRAM: call->result = (int32_t)glCreateProgram(); break;
        case NG_OP_DELETE_PROGRAM: glDeleteProgram(A_U(0)); break;
        case NG_OP_ATTACH_SHADER: glAttachShader(A_U(0), A_U(1)); break;
        case NG_OP_DETACH_SHADER: glDetachShader(A_U(0), A_U(1)); break;
        case NG_OP_BIND_ATTRIB_LOCATION:
            glBindAttribLocation(A_U(0), A_U(1), (const GLchar *)call->blob);
            break;
        case NG_OP_LINK_PROGRAM: glLinkProgram(A_U(0)); break;
        case NG_OP_VALIDATE_PROGRAM: glValidateProgram(A_U(0)); break;
        case NG_OP_GET_PROGRAM_IV: {
            GLint v = 0;
            glGetProgramiv(A_U(0), A_U(1), &v);
            memcpy(call->out, &v, sizeof v);
            call->out_written = sizeof v;
            break;
        }
        case NG_OP_USE_PROGRAM: glUseProgram(A_U(0)); break;
        case NG_OP_GET_ATTRIB_LOCATION:
            call->result = glGetAttribLocation(A_U(0), (const GLchar *)call->blob);
            break;
        case NG_OP_GET_UNIFORM_LOCATION:
            call->result = glGetUniformLocation(A_U(0), (const GLchar *)call->blob);
            break;
        case NG_OP_GET_ACTIVE_ATTRIB:
        case NG_OP_GET_ACTIVE_UNIFORM: {
            /* Internal result layout, documented in API-COVERAGE.md:
             *   u32 size, u32 type, then a NUL-terminated name. */
            GLint size = 0; GLenum type = 0; GLsizei len = 0;
            char name[128];
            if (call->out_cap < 9) return NG_BAD_ARGUMENT;
            if (call->op == NG_OP_GET_ACTIVE_ATTRIB)
                glGetActiveAttrib(A_U(0), A_U(1), (GLsizei)sizeof name, &len, &size, &type, name);
            else
                glGetActiveUniform(A_U(0), A_U(1), (GLsizei)sizeof name, &len, &size, &type, name);
            size_t need = 8 + (size_t)len + 1;
            if (call->out_cap < need) return NG_QUOTA;
            unsigned char *p = (unsigned char *)call->out;
            uint32_t a32 = (uint32_t)size, b32 = (uint32_t)type;
            memcpy(p, &a32, 4); memcpy(p + 4, &b32, 4);
            memcpy(p + 8, name, (size_t)len);
            p[8 + len] = 0;
            call->out_written = need;
            break;
        }
        /* --- C --- */
        case NG_OP_UNIFORM1I: glUniform1i(A_I(0), A_I(1)); break;
        case NG_OP_UNIFORM1F: glUniform1f(A_I(0), A_F(1)); break;
        case NG_OP_UNIFORM2F: glUniform2f(A_I(0), A_F(1), A_F(2)); break;
        case NG_OP_UNIFORM3F: glUniform3f(A_I(0), A_F(1), A_F(2), A_F(3)); break;
        case NG_OP_UNIFORM4F: glUniform4f(A_I(0), A_F(1), A_F(2), A_F(3), A_F(4)); break;
        case NG_OP_UNIFORM1FV: glUniform1fv(A_I(0), A_I(1), (const GLfloat *)call->blob); break;
        case NG_OP_UNIFORM4FV: glUniform4fv(A_I(0), A_I(1), (const GLfloat *)call->blob); break;
        case NG_OP_UNIFORM_MATRIX4FV:
            glUniformMatrix4fv(A_I(0), A_I(1), A_B(2), (const GLfloat *)call->blob);
            break;
        case NG_OP_GET_UNIFORMFV: {
            GLfloat v[16];
            GLint count = 0;
            glGetUniformfv(A_U(0), A_I(1), v);
            glGetProgramiv(0, GL_ACTIVE_UNIFORMS, &count);   /* not used for sizing */
            size_t need = 16 * sizeof(GLfloat);
            if (call->out_cap < need) return NG_BAD_ARGUMENT;
            memcpy(call->out, v, need);
            call->out_written = need;
            break;
        }
        /* --- D --- */
        case NG_OP_VIEWPORT: glViewport(A_I(0), A_I(1), (GLsizei)A_SZ(2), (GLsizei)A_SZ(3)); break;
        case NG_OP_SCISSOR: glScissor(A_I(0), A_I(1), (GLsizei)A_SZ(2), (GLsizei)A_SZ(3)); break;
        case NG_OP_ENABLE: glEnable(A_U(0)); break;
        case NG_OP_DISABLE: glDisable(A_U(0)); break;
        case NG_OP_CLEAR_COLOR: glClearColor(A_F(0), A_F(1), A_F(2), A_F(3)); break;
        case NG_OP_CLEAR_DEPTHF: glClearDepthf(A_F(0)); break;
        case NG_OP_CLEAR_STENCIL: glClearStencil(A_I(0)); break;
        case NG_OP_CLEAR: glClear(A_U(0)); break;
        case NG_OP_COLOR_MASK: glColorMask(A_B(0), A_B(1), A_B(2), A_B(3)); break;
        case NG_OP_DEPTH_MASK: glDepthMask(A_B(0)); break;
        case NG_OP_DEPTH_FUNC: glDepthFunc(A_U(0)); break;
        case NG_OP_DEPTH_RANGEF: glDepthRangef(A_F(0), A_F(1)); break;
        case NG_OP_BLEND_FUNC: glBlendFunc(A_U(0), A_U(1)); break;
        case NG_OP_BLEND_FUNC_SEPARATE: glBlendFuncSeparate(A_U(0), A_U(1), A_U(2), A_U(3)); break;
        case NG_OP_BLEND_EQUATION: glBlendEquation(A_U(0)); break;
        case NG_OP_BLEND_EQUATION_SEPARATE: glBlendEquationSeparate(A_U(0), A_U(1)); break;
        case NG_OP_BLEND_COLOR: glBlendColor(A_F(0), A_F(1), A_F(2), A_F(3)); break;
        case NG_OP_CULL_FACE: glCullFace(A_U(0)); break;
        case NG_OP_FRONT_FACE: glFrontFace(A_U(0)); break;
        case NG_OP_LINE_WIDTH: glLineWidth(A_F(0)); break;
        case NG_OP_POLYGON_OFFSET: glPolygonOffset(A_F(0), A_F(1)); break;
        case NG_OP_SAMPLE_COVERAGE: glSampleCoverage(A_F(0), A_B(1)); break;
        case NG_OP_HINT: glHint(A_U(0), A_U(1)); break;
        case NG_OP_STENCIL_FUNC: glStencilFunc(A_U(0), A_I(1), A_U(2)); break;
        case NG_OP_STENCIL_OP: glStencilOp(A_U(0), A_U(1), A_U(2)); break;
        case NG_OP_STENCIL_MASK: glStencilMask(A_U(0)); break;
        case NG_OP_PIXEL_STOREI: glPixelStorei(A_U(0), A_I(1)); break;
        /* --- E --- */
        case NG_OP_GEN_BUFFERS: {
            size_t n = A_SZ(0);
            if (n > call->out_cap / sizeof(GLuint)) return NG_BAD_ARGUMENT;
            glGenBuffers((GLsizei)n, (GLuint *)call->out);
            call->out_written = n * sizeof(GLuint);
            break;
        }
        case NG_OP_DELETE_BUFFERS:
            glDeleteBuffers((GLsizei)A_SZ(0), (const GLuint *)call->blob);
            break;
        case NG_OP_BIND_BUFFER: glBindBuffer(A_U(0), A_U(1)); break;
        case NG_OP_BUFFER_DATA: {
            size_t bytes = call->blob_len;
            glBufferData(A_U(0), (GLsizeiptr)bytes, bytes ? call->blob : NULL, A_U(2));
            break;
        }
        case NG_OP_BUFFER_SUB_DATA: {
            glBufferSubData(A_U(0), (GLintptr)A_SZ(1), (GLsizeiptr)call->blob_len, call->blob);
            break;
        }
        case NG_OP_GET_BUFFER_PARAMETERIV: {
            GLint v = 0;
            glGetBufferParameteriv(A_U(0), A_U(1), &v);
            memcpy(call->out, &v, sizeof v);
            call->out_written = sizeof v;
            break;
        }
        case NG_OP_VERTEX_ATTRIB_POINTER: {
            const void *ptr;
            if (call->flags & NG_CALL_FLAG_BUFFER_OFFSET)
                ptr = (const void *)(uintptr_t)A_SZ(5);   /* byte offset into bound buffer */
            else
                ptr = call->blob;                          /* client array */
            glVertexAttribPointer(A_U(0), A_I(1), A_U(2), A_B(3), A_I(4), ptr);
            break;
        }
        case NG_OP_ENABLE_VERTEX_ATTRIB_ARRAY: glEnableVertexAttribArray(A_U(0)); break;
        case NG_OP_DISABLE_VERTEX_ATTRIB_ARRAY: glDisableVertexAttribArray(A_U(0)); break;
        case NG_OP_VERTEX_ATTRIB4F: glVertexAttrib4f(A_U(0), A_F(1), A_F(2), A_F(3), A_F(4)); break;
        case NG_OP_GET_VERTEX_ATTRIBIV: {
            GLint v = 0;
            glGetVertexAttribiv(A_U(0), A_U(1), &v);
            memcpy(call->out, &v, sizeof v);
            call->out_written = sizeof v;
            break;
        }
        /* --- F --- */
        case NG_OP_ACTIVE_TEXTURE: glActiveTexture(A_U(0)); break;
        case NG_OP_GEN_TEXTURES: {
            size_t n = A_SZ(0);
            if (n > call->out_cap / sizeof(GLuint)) return NG_BAD_ARGUMENT;
            glGenTextures((GLsizei)n, (GLuint *)call->out);
            call->out_written = n * sizeof(GLuint);
            break;
        }
        case NG_OP_DELETE_TEXTURES:
            glDeleteTextures((GLsizei)A_SZ(0), (const GLuint *)call->blob);
            break;
        case NG_OP_BIND_TEXTURE: glBindTexture(A_U(0), A_U(1)); break;
        case NG_OP_TEX_IMAGE_2D: {
            const void *px = call->blob_len ? call->blob : NULL;
            glTexImage2D(A_U(0), A_I(1), A_I(2), (GLsizei)A_SZ(3), (GLsizei)A_SZ(4), A_I(5),
                         A_U(6), A_U(7), px);
            break;
        }
        case NG_OP_TEX_SUB_IMAGE_2D: {
            const void *px = call->blob_len ? call->blob : NULL;
            glTexSubImage2D(A_U(0), A_I(1), A_I(2), A_I(3), (GLsizei)A_SZ(4), (GLsizei)A_SZ(5),
                            A_U(6), A_U(7), px);
            break;
        }
        case NG_OP_TEX_PARAMETERI: glTexParameteri(A_U(0), A_U(1), A_I(2)); break;
        case NG_OP_TEX_PARAMETERF: glTexParameterf(A_U(0), A_U(1), A_F(2)); break;
        case NG_OP_GET_TEX_PARAMETERIV: {
            GLint v = 0;
            glGetTexParameteriv(A_U(0), A_U(1), &v);
            memcpy(call->out, &v, sizeof v);
            call->out_written = sizeof v;
            break;
        }
        case NG_OP_GENERATE_MIPMAP: glGenerateMipmap(A_U(0)); break;
        /* --- G --- */
        case NG_OP_GEN_FRAMEBUFFERS: {
            size_t n = A_SZ(0);
            if (n > call->out_cap / sizeof(GLuint)) return NG_BAD_ARGUMENT;
            glGenFramebuffers((GLsizei)n, (GLuint *)call->out);
            call->out_written = n * sizeof(GLuint);
            break;
        }
        case NG_OP_DELETE_FRAMEBUFFERS:
            glDeleteFramebuffers((GLsizei)A_SZ(0), (const GLuint *)call->blob);
            break;
        case NG_OP_BIND_FRAMEBUFFER: glBindFramebuffer(A_U(0), A_U(1)); break;
        case NG_OP_CHECK_FRAMEBUFFER_STATUS: call->result = (int32_t)glCheckFramebufferStatus(A_U(0)); break;
        case NG_OP_FRAMEBUFFER_TEXTURE_2D:
            glFramebufferTexture2D(A_U(0), A_U(1), A_U(2), A_U(3), A_I(4));
            break;
        case NG_OP_FRAMEBUFFER_RENDERBUFFER:
            glFramebufferRenderbuffer(A_U(0), A_U(1), A_U(2), A_U(3));
            break;
        case NG_OP_GET_FRAMEBUFFER_ATTACHMENT_PARAMETERIV: {
            GLint v = 0;
            glGetFramebufferAttachmentParameteriv(A_U(0), A_U(1), A_U(2), &v);
            memcpy(call->out, &v, sizeof v);
            call->out_written = sizeof v;
            break;
        }
        case NG_OP_GEN_RENDERBUFFERS: {
            size_t n = A_SZ(0);
            if (n > call->out_cap / sizeof(GLuint)) return NG_BAD_ARGUMENT;
            glGenRenderbuffers((GLsizei)n, (GLuint *)call->out);
            call->out_written = n * sizeof(GLuint);
            break;
        }
        case NG_OP_DELETE_RENDERBUFFERS:
            glDeleteRenderbuffers((GLsizei)A_SZ(0), (const GLuint *)call->blob);
            break;
        case NG_OP_BIND_RENDERBUFFER: glBindRenderbuffer(A_U(0), A_U(1)); break;
        case NG_OP_RENDERBUFFER_STORAGE:
            glRenderbufferStorage(A_U(0), A_U(1), (GLsizei)A_SZ(2), (GLsizei)A_SZ(3));
            break;
        case NG_OP_GET_RENDERBUFFER_PARAMETERIV: {
            GLint v = 0;
            glGetRenderbufferParameteriv(A_U(0), A_U(1), &v);
            memcpy(call->out, &v, sizeof v);
            call->out_written = sizeof v;
            break;
        }
        /* --- H --- */
        case NG_OP_DRAW_ARRAYS: glDrawArrays(A_U(0), A_I(1), (GLsizei)A_SZ(2)); break;
        case NG_OP_DRAW_ELEMENTS: {
            const void *idx;
            if (call->flags & NG_CALL_FLAG_BUFFER_OFFSET) {
                idx = (const void *)(uintptr_t)A_SZ(3);
            } else {
                /* Client-side index array: `count` indices of the given type must
                 * actually be present, or the driver would read past the blob.
                 * This is the protocol-boundary range check for indexed draws. */
                size_t isz = 0;
                switch (A_U(2)) {
                    case GL_UNSIGNED_BYTE: isz = 1; break;
                    case GL_UNSIGNED_SHORT: isz = 2; break;
                    default: return NG_UNSUPPORTED;   /* not a legal ES2 index type */
                }
                size_t need = 0;
                if (ng_mul_size(A_SZ(1), isz, &need)) return NG_BAD_ARGUMENT;
                if (call->blob_len < need) return NG_BAD_ARGUMENT;
                idx = call->blob;
            }
            glDrawElements(A_U(0), (GLsizei)A_SZ(1), A_U(2), idx);
            break;
        }
        case NG_OP_READ_PIXELS: {
            size_t bpp = ng_pixel_bytes(A_U(4), A_U(5));
            if (!bpp) return NG_UNSUPPORTED;
            size_t span = 0, stride = 0;
            GLint align = 4;
            glGetIntegerv(GL_PACK_ALIGNMENT, &align);
            if (ng_pixel_span(A_SZ(2), A_SZ(3), bpp, (size_t)align, &span, &stride))
                return NG_BAD_ARGUMENT;
            if (call->out_cap < span) return NG_BAD_ARGUMENT;
            glReadPixels(A_I(0), A_I(1), (GLsizei)A_SZ(2), (GLsizei)A_SZ(3), A_U(4), A_U(5),
                         call->out);
            call->out_written = span;
            break;
        }
        case NG_OP_FLUSH: glFlush(); break;
        case NG_OP_FINISH: glFinish(); break;
        case NG_OP_IS_BUFFER: call->result = glIsBuffer(A_U(0)); break;
        case NG_OP_IS_TEXTURE: call->result = glIsTexture(A_U(0)); break;
        case NG_OP_IS_SHADER: call->result = glIsShader(A_U(0)); break;
        case NG_OP_IS_PROGRAM: call->result = glIsProgram(A_U(0)); break;
        case NG_OP_IS_FRAMEBUFFER: call->result = glIsFramebuffer(A_U(0)); break;
        case NG_OP_IS_RENDERBUFFER: call->result = glIsRenderbuffer(A_U(0)); break;
        default: return NG_UNSUPPORTED;
    }
    return NG_OK;
}

ng_status ng_backend_read_pixels(ng_backend *b, ng_id ctx, const ng_readback_desc *d) {
    if (!b || !d) return NG_BAD_ARGUMENT;
    ng_ctx_slot *s = slot_of(b, ctx);
    if (!s) return NG_BAD_ARGUMENT;
    if (s->lost) return NG_LOST;
    if ([EAGLContext currentContext] != s->obj) return NG_BAD_ARGUMENT;

    size_t bpp = ng_pixel_bytes(d->format, d->type);
    if (!bpp) return NG_UNSUPPORTED;
    size_t span = 0, stride = 0;
    if (ng_pixel_span(d->width, d->height, bpp, d->pack_alignment, &span, &stride))
        return NG_BAD_ARGUMENT;
    if (!d->dst || d->byte_length < span) return NG_BAD_ARGUMENT;

    GLint prev_align = 4;
    glGetIntegerv(GL_PACK_ALIGNMENT, &prev_align);
    glPixelStorei(GL_PACK_ALIGNMENT, (GLint)d->pack_alignment);
    glReadPixels(d->x, d->y, (GLsizei)d->width, (GLsizei)d->height, d->format, d->type, d->dst);
    glPixelStorei(GL_PACK_ALIGNMENT, prev_align);
    if (d->origin == 1) {
        /* Flip exactly once, row-wise, in place with one scratch row. */
        unsigned char *base = (unsigned char *)d->dst;
        unsigned char *tmp = (unsigned char *)malloc(stride);
        if (!tmp) return NG_NO_MEMORY;
        for (size_t y = 0; y < (size_t)d->height / 2; y++) {
            unsigned char *a = base + y * stride;
            unsigned char *b2 = base + ((size_t)d->height - 1 - y) * stride;
            memcpy(tmp, a, stride);
            memcpy(a, b2, stride);
            memcpy(b2, tmp, stride);
        }
        free(tmp);
    }
    return NG_OK;
}

ng_status ng_backend_flush(ng_backend *b, ng_id ctx) {
    ng_ctx_slot *s = b ? slot_of(b, ctx) : NULL;
    if (!b || !s) return NG_BAD_ARGUMENT;
    if (s->lost) return NG_LOST;
    glFlush();
    return NG_OK;
}

ng_status ng_backend_finish(ng_backend *b, ng_id ctx) {
    ng_ctx_slot *s = b ? slot_of(b, ctx) : NULL;
    if (!b || !s) return NG_BAD_ARGUMENT;
    if (s->lost) return NG_LOST;
    glFinish();
    return NG_OK;
}

ng_status ng_backend_health(ng_backend *b) { return b ? b->health : NG_BAD_ARGUMENT; }
const char *ng_backend_name(ng_backend *b) { return b ? b->name : NULL; }

static const char *string_for(ng_backend *b, ng_id ctx, GLenum which) {
    ng_ctx_slot *s = b ? slot_of(b, ctx) : NULL;
    if (!s || s->lost) return NULL;
    if ([EAGLContext currentContext] != s->obj) return NULL;
    const GLubyte *p = glGetString(which);
    return p ? (const char *)p : NULL;
}

const char *ng_backend_gl_version(ng_backend *b, ng_id c) { return string_for(b, c, GL_VERSION); }
const char *ng_backend_gl_vendor(ng_backend *b, ng_id c) { return string_for(b, c, GL_VENDOR); }
const char *ng_backend_gl_renderer(ng_backend *b, ng_id c) { return string_for(b, c, GL_RENDERER); }
const char *ng_backend_glsl_version(ng_backend *b, ng_id c) {
    return string_for(b, c, GL_SHADING_LANGUAGE_VERSION);
}
