/* ng_ops.h — the NanoGLES GLES2 operation catalogue.
 *
 * One X-macro list is the single source of truth for:
 *   - the opcode enum (wire + local dispatch)
 *   - the typed argument schema (validation shared by the local and wire paths)
 *   - the rows of API-COVERAGE.md
 *
 * Adding an op is one line. Renumbering an existing op is a protocol break and
 * requires a version bump (ng_protocol.h).
 *
 * Normalisation, stated once so nobody mistakes it for GL's signature:
 *   - array-in GL parameters (glDeleteBuffers' name array) travel as an explicit
 *     BLOB_IN plus a count slot; a length-1 array is the same op with a 4-byte blob;
 *   - every `GLuint *out` array (glGenBuffers, glGetShaderiv, …) is delivered
 *     through ng_gl_call.out with NG_R_BYTES, never as an address argument;
 *   - client-side pointers (vertex arrays, pixel data) are byte offsets into the
 *     call's blob, never an address.
 *
 * Scope: this is the *declared supported subset*, not a claim of GLES2
 * conformance. Ops absent from the list are unknown; the backend returns
 * NG_UNSUPPORTED and executes nothing. Work-order §8.2 groups grow here only
 * when a real fixture requires them — never advertised in advance.
 */
#ifndef NG_OPS_H
#define NG_OPS_H

#include "ng_backend.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NG_OP_LIST(X)                                                                                            \
    /* --- group A: context / query ------------------------------------------------------------ */              \
    X(NG_OP_GET_ERROR, "glGetError", 0, NG_R_INT, NG_A_NONE)                       \
    X(NG_OP_GET_INTEGERV, "glGetIntegerv", 1, NG_R_BYTES, NG_A_ENUM)                     \
    X(NG_OP_GET_FLOATV, "glGetFloatv", 1, NG_R_BYTES, NG_A_ENUM)                     \
    X(NG_OP_IS_ENABLED, "glIsEnabled", 1, NG_R_INT, NG_A_ENUM)                       \
    X(NG_OP_GET_SHADER_PRECISION_FORMAT, "glGetShaderPrecisionFormat", 2, NG_R_BYTES, NG_A_ENUM, NG_A_ENUM) \
    /* --- group B: shader / program ----------------------------------------------------------- */             \
    X(NG_OP_CREATE_SHADER, "glCreateShader", 1, NG_R_INT, NG_A_ENUM)                       \
    X(NG_OP_DELETE_SHADER, "glDeleteShader", 1, NG_R_VOID, NG_A_NAME)                      \
    X(NG_OP_SHADER_SOURCE, "glShaderSource", 2, NG_R_VOID, NG_A_NAME, NG_A_BLOB_IN)        \
    X(NG_OP_COMPILE_SHADER, "glCompileShader", 1, NG_R_VOID, NG_A_NAME)                      \
    X(NG_OP_GET_SHADER_IV, "glGetShaderiv", 2, NG_R_BYTES, NG_A_NAME, NG_A_ENUM)          \
    X(NG_OP_GET_SHADER_INFO_LOG, "glGetShaderInfoLog", 1, NG_R_BYTES, NG_A_NAME)                     \
    X(NG_OP_CREATE_PROGRAM, "glCreateProgram", 0, NG_R_INT, NG_A_NONE)                       \
    X(NG_OP_DELETE_PROGRAM, "glDeleteProgram", 1, NG_R_VOID, NG_A_NAME)                      \
    X(NG_OP_ATTACH_SHADER, "glAttachShader", 2, NG_R_VOID, NG_A_NAME, NG_A_NAME)           \
    X(NG_OP_DETACH_SHADER, "glDetachShader", 2, NG_R_VOID, NG_A_NAME, NG_A_NAME)           \
    X(NG_OP_BIND_ATTRIB_LOCATION, "glBindAttribLocation", 3, NG_R_VOID, NG_A_NAME, NG_A_UINT, NG_A_STRING) \
    X(NG_OP_LINK_PROGRAM, "glLinkProgram", 1, NG_R_VOID, NG_A_NAME)                      \
    X(NG_OP_VALIDATE_PROGRAM, "glValidateProgram", 1, NG_R_VOID, NG_A_NAME)                      \
    X(NG_OP_GET_PROGRAM_IV, "glGetProgramiv", 2, NG_R_BYTES, NG_A_NAME, NG_A_ENUM)          \
    X(NG_OP_GET_PROGRAM_INFO_LOG, "glGetProgramInfoLog", 1, NG_R_BYTES, NG_A_NAME)                     \
    X(NG_OP_USE_PROGRAM, "glUseProgram", 1, NG_R_VOID, NG_A_NAME)                      \
    X(NG_OP_GET_ATTRIB_LOCATION, "glGetAttribLocation", 2, NG_R_INT, NG_A_NAME, NG_A_STRING)          \
    X(NG_OP_GET_UNIFORM_LOCATION, "glGetUniformLocation", 2, NG_R_INT, NG_A_NAME, NG_A_STRING)          \
    X(NG_OP_GET_ACTIVE_ATTRIB, "glGetActiveAttrib", 2, NG_R_BYTES, NG_A_NAME, NG_A_UINT)          \
    X(NG_OP_GET_ACTIVE_UNIFORM, "glGetActiveUniform", 2, NG_R_BYTES, NG_A_NAME, NG_A_UINT)          \
    /* --- group C: uniforms ------------------------------------------------------------------- */             \
    X(NG_OP_UNIFORM1I, "glUniform1i", 2, NG_R_VOID, NG_A_INT, NG_A_INT)             \
    X(NG_OP_UNIFORM1F, "glUniform1f", 2, NG_R_VOID, NG_A_INT, NG_A_FLOAT)           \
    X(NG_OP_UNIFORM2F, "glUniform2f", 3, NG_R_VOID, NG_A_INT, NG_A_FLOAT, NG_A_FLOAT) \
    X(NG_OP_UNIFORM3F, "glUniform3f", 4, NG_R_VOID, NG_A_INT, NG_A_FLOAT, NG_A_FLOAT, NG_A_FLOAT) \
    X(NG_OP_UNIFORM4F, "glUniform4f", 5, NG_R_VOID, NG_A_INT, NG_A_FLOAT, NG_A_FLOAT, NG_A_FLOAT, NG_A_FLOAT) \
    X(NG_OP_UNIFORM1FV, "glUniform1fv", 3, NG_R_VOID, NG_A_INT, NG_A_UINT, NG_A_BLOB_IN) \
    X(NG_OP_UNIFORM4FV, "glUniform4fv", 3, NG_R_VOID, NG_A_INT, NG_A_UINT, NG_A_BLOB_IN) \
    X(NG_OP_UNIFORM_MATRIX4FV, "glUniformMatrix4fv", 4, NG_R_VOID, NG_A_INT, NG_A_UINT, NG_A_BOOL, NG_A_BLOB_IN) \
    X(NG_OP_GET_UNIFORMFV, "glGetUniformfv", 2, NG_R_BYTES, NG_A_NAME, NG_A_INT)           \
    /* --- group D: clear / fixed-function state ----------------------------------------------- */             \
    X(NG_OP_VIEWPORT, "glViewport", 4, NG_R_VOID, NG_A_INT, NG_A_INT, NG_A_SIZE, NG_A_SIZE) \
    X(NG_OP_SCISSOR, "glScissor", 4, NG_R_VOID, NG_A_INT, NG_A_INT, NG_A_SIZE, NG_A_SIZE) \
    X(NG_OP_ENABLE, "glEnable", 1, NG_R_VOID, NG_A_ENUM)                      \
    X(NG_OP_DISABLE, "glDisable", 1, NG_R_VOID, NG_A_ENUM)                      \
    X(NG_OP_CLEAR_COLOR, "glClearColor", 4, NG_R_VOID, NG_A_FLOAT, NG_A_FLOAT, NG_A_FLOAT, NG_A_FLOAT) \
    X(NG_OP_CLEAR_DEPTHF, "glClearDepthf", 1, NG_R_VOID, NG_A_FLOAT)                     \
    X(NG_OP_CLEAR_STENCIL, "glClearStencil", 1, NG_R_VOID, NG_A_INT)                       \
    X(NG_OP_CLEAR, "glClear", 1, NG_R_VOID, NG_A_UINT)                      \
    X(NG_OP_COLOR_MASK, "glColorMask", 4, NG_R_VOID, NG_A_BOOL, NG_A_BOOL, NG_A_BOOL, NG_A_BOOL) \
    X(NG_OP_DEPTH_MASK, "glDepthMask", 1, NG_R_VOID, NG_A_BOOL)                      \
    X(NG_OP_DEPTH_FUNC, "glDepthFunc", 1, NG_R_VOID, NG_A_ENUM)                      \
    X(NG_OP_DEPTH_RANGEF, "glDepthRangef", 2, NG_R_VOID, NG_A_FLOAT, NG_A_FLOAT)         \
    X(NG_OP_BLEND_FUNC, "glBlendFunc", 2, NG_R_VOID, NG_A_ENUM, NG_A_ENUM)           \
    X(NG_OP_BLEND_FUNC_SEPARATE, "glBlendFuncSeparate", 4, NG_R_VOID, NG_A_ENUM, NG_A_ENUM, NG_A_ENUM, NG_A_ENUM) \
    X(NG_OP_BLEND_EQUATION, "glBlendEquation", 1, NG_R_VOID, NG_A_ENUM)                      \
    X(NG_OP_BLEND_EQUATION_SEPARATE, "glBlendEquationSeparate", 2, NG_R_VOID, NG_A_ENUM, NG_A_ENUM)           \
    X(NG_OP_BLEND_COLOR, "glBlendColor", 4, NG_R_VOID, NG_A_FLOAT, NG_A_FLOAT, NG_A_FLOAT, NG_A_FLOAT) \
    X(NG_OP_CULL_FACE, "glCullFace", 1, NG_R_VOID, NG_A_ENUM)                      \
    X(NG_OP_FRONT_FACE, "glFrontFace", 1, NG_R_VOID, NG_A_ENUM)                      \
    X(NG_OP_LINE_WIDTH, "glLineWidth", 1, NG_R_VOID, NG_A_FLOAT)                     \
    X(NG_OP_POLYGON_OFFSET, "glPolygonOffset", 2, NG_R_VOID, NG_A_FLOAT, NG_A_FLOAT)         \
    X(NG_OP_SAMPLE_COVERAGE, "glSampleCoverage", 2, NG_R_VOID, NG_A_FLOAT, NG_A_BOOL)           \
    X(NG_OP_HINT, "glHint", 2, NG_R_VOID, NG_A_ENUM, NG_A_ENUM)            \
    X(NG_OP_STENCIL_FUNC, "glStencilFunc", 3, NG_R_VOID, NG_A_ENUM, NG_A_INT, NG_A_UINT) \
    X(NG_OP_STENCIL_OP, "glStencilOp", 3, NG_R_VOID, NG_A_ENUM, NG_A_ENUM, NG_A_ENUM) \
    X(NG_OP_STENCIL_MASK, "glStencilMask", 1, NG_R_VOID, NG_A_UINT)                      \
    X(NG_OP_PIXEL_STOREI, "glPixelStorei", 2, NG_R_VOID, NG_A_ENUM, NG_A_INT)            \
    /* --- group E: buffers / vertex attributes ------------------------------------------------ */             \
    X(NG_OP_GEN_BUFFERS, "glGenBuffers", 1, NG_R_BYTES, NG_A_SIZE)                     \
    X(NG_OP_DELETE_BUFFERS, "glDeleteBuffers", 2, NG_R_VOID, NG_A_SIZE, NG_A_BLOB_IN)        \
    X(NG_OP_BIND_BUFFER, "glBindBuffer", 2, NG_R_VOID, NG_A_ENUM, NG_A_NAME)           \
    X(NG_OP_BUFFER_DATA, "glBufferData", 3, NG_R_VOID, NG_A_ENUM, NG_A_BLOB_IN, NG_A_ENUM) \
    X(NG_OP_BUFFER_SUB_DATA, "glBufferSubData", 3, NG_R_VOID, NG_A_ENUM, NG_A_SIZE, NG_A_BLOB_IN) \
    X(NG_OP_GET_BUFFER_PARAMETERIV, "glGetBufferParameteriv", 2, NG_R_BYTES, NG_A_ENUM, NG_A_ENUM)          \
    X(NG_OP_VERTEX_ATTRIB_POINTER, "glVertexAttribPointer", 6, NG_R_VOID, NG_A_UINT, NG_A_INT, NG_A_ENUM, NG_A_BOOL, NG_A_INT, NG_A_BLOB_IN) \
    X(NG_OP_ENABLE_VERTEX_ATTRIB_ARRAY, "glEnableVertexAttribArray", 1, NG_R_VOID, NG_A_UINT)                  \
    X(NG_OP_DISABLE_VERTEX_ATTRIB_ARRAY, "glDisableVertexAttribArray", 1, NG_R_VOID, NG_A_UINT)                  \
    X(NG_OP_VERTEX_ATTRIB4F, "glVertexAttrib4f", 5, NG_R_VOID, NG_A_UINT, NG_A_FLOAT, NG_A_FLOAT, NG_A_FLOAT, NG_A_FLOAT) \
    X(NG_OP_GET_VERTEX_ATTRIBIV, "glGetVertexAttribiv", 2, NG_R_BYTES, NG_A_UINT, NG_A_ENUM)         \
    /* --- group F: textures ------------------------------------------------------------------- */             \
    X(NG_OP_ACTIVE_TEXTURE, "glActiveTexture", 1, NG_R_VOID, NG_A_ENUM)                      \
    X(NG_OP_GEN_TEXTURES, "glGenTextures", 1, NG_R_BYTES, NG_A_SIZE)                     \
    X(NG_OP_DELETE_TEXTURES, "glDeleteTextures", 2, NG_R_VOID, NG_A_SIZE, NG_A_BLOB_IN)        \
    X(NG_OP_BIND_TEXTURE, "glBindTexture", 2, NG_R_VOID, NG_A_ENUM, NG_A_NAME)           \
    X(NG_OP_TEX_IMAGE_2D, "glTexImage2D", 9, NG_R_VOID, NG_A_ENUM, NG_A_INT, NG_A_INT, NG_A_SIZE, NG_A_SIZE, NG_A_INT, NG_A_ENUM, NG_A_ENUM, NG_A_BLOB_IN) \
    X(NG_OP_TEX_SUB_IMAGE_2D, "glTexSubImage2D", 9, NG_R_VOID, NG_A_ENUM, NG_A_INT, NG_A_INT, NG_A_INT, NG_A_SIZE, NG_A_SIZE, NG_A_ENUM, NG_A_ENUM, NG_A_BLOB_IN) \
    X(NG_OP_TEX_PARAMETERI, "glTexParameteri", 3, NG_R_VOID, NG_A_ENUM, NG_A_ENUM, NG_A_INT) \
    X(NG_OP_TEX_PARAMETERF, "glTexParameterf", 3, NG_R_VOID, NG_A_ENUM, NG_A_ENUM, NG_A_FLOAT) \
    X(NG_OP_GET_TEX_PARAMETERIV, "glGetTexParameteriv", 2, NG_R_BYTES, NG_A_ENUM, NG_A_ENUM)          \
    X(NG_OP_GENERATE_MIPMAP, "glGenerateMipmap", 1, NG_R_VOID, NG_A_ENUM)                      \
    /* --- group G: framebuffer / renderbuffer ------------------------------------------------- */             \
    X(NG_OP_GEN_FRAMEBUFFERS, "glGenFramebuffers", 1, NG_R_BYTES, NG_A_SIZE)                     \
    X(NG_OP_DELETE_FRAMEBUFFERS, "glDeleteFramebuffers", 2, NG_R_VOID, NG_A_SIZE, NG_A_BLOB_IN)        \
    X(NG_OP_BIND_FRAMEBUFFER, "glBindFramebuffer", 2, NG_R_VOID, NG_A_ENUM, NG_A_NAME)           \
    X(NG_OP_CHECK_FRAMEBUFFER_STATUS, "glCheckFramebufferStatus", 1, NG_R_INT, NG_A_ENUM)                       \
    X(NG_OP_FRAMEBUFFER_TEXTURE_2D, "glFramebufferTexture2D", 5, NG_R_VOID, NG_A_ENUM, NG_A_ENUM, NG_A_ENUM, NG_A_NAME, NG_A_INT) \
    X(NG_OP_FRAMEBUFFER_RENDERBUFFER, "glFramebufferRenderbuffer", 4, NG_R_VOID, NG_A_ENUM, NG_A_ENUM, NG_A_ENUM, NG_A_NAME) \
    X(NG_OP_GET_FRAMEBUFFER_ATTACHMENT_PARAMETERIV, "glGetFramebufferAttachmentParameteriv", 3, NG_R_BYTES, NG_A_ENUM, NG_A_ENUM, NG_A_ENUM) \
    X(NG_OP_GEN_RENDERBUFFERS, "glGenRenderbuffers", 1, NG_R_BYTES, NG_A_SIZE)                     \
    X(NG_OP_DELETE_RENDERBUFFERS, "glDeleteRenderbuffers", 2, NG_R_VOID, NG_A_SIZE, NG_A_BLOB_IN)        \
    X(NG_OP_BIND_RENDERBUFFER, "glBindRenderbuffer", 2, NG_R_VOID, NG_A_ENUM, NG_A_NAME)           \
    X(NG_OP_RENDERBUFFER_STORAGE, "glRenderbufferStorage", 4, NG_R_VOID, NG_A_ENUM, NG_A_ENUM, NG_A_SIZE, NG_A_SIZE) \
    X(NG_OP_GET_RENDERBUFFER_PARAMETERIV, "glGetRenderbufferParameteriv", 2, NG_R_BYTES, NG_A_ENUM, NG_A_ENUM)   \
    /* --- group H: draw / sync / object tests ------------------------------------------------ */             \
    X(NG_OP_DRAW_ARRAYS, "glDrawArrays", 3, NG_R_VOID, NG_A_ENUM, NG_A_INT, NG_A_SIZE) \
    X(NG_OP_DRAW_ELEMENTS, "glDrawElements", 4, NG_R_VOID, NG_A_ENUM, NG_A_SIZE, NG_A_ENUM, NG_A_BLOB_IN) \
    X(NG_OP_READ_PIXELS, "glReadPixels", 6, NG_R_BYTES, NG_A_INT, NG_A_INT, NG_A_SIZE, NG_A_SIZE, NG_A_ENUM, NG_A_ENUM) \
    X(NG_OP_FLUSH, "glFlush", 0, NG_R_VOID, NG_A_NONE)                       \
    X(NG_OP_FINISH, "glFinish", 0, NG_R_VOID, NG_A_NONE)                       \
    X(NG_OP_IS_BUFFER, "glIsBuffer", 1, NG_R_INT, NG_A_NAME)                       \
    X(NG_OP_IS_TEXTURE, "glIsTexture", 1, NG_R_INT, NG_A_NAME)                       \
    X(NG_OP_IS_SHADER, "glIsShader", 1, NG_R_INT, NG_A_NAME)                       \
    X(NG_OP_IS_PROGRAM, "glIsProgram", 1, NG_R_INT, NG_A_NAME)                       \
    X(NG_OP_IS_FRAMEBUFFER, "glIsFramebuffer", 1, NG_R_INT, NG_A_NAME)                       \
    X(NG_OP_IS_RENDERBUFFER, "glIsRenderbuffer", 1, NG_R_INT, NG_A_NAME)

typedef enum ng_opcode {
    NG_OP_INVALID = 0,
#define NG_OP_ENUM(id, name, argc, res, ...) id,
    NG_OP_LIST(NG_OP_ENUM)
#undef NG_OP_ENUM
    NG_OP_COUNT
} ng_opcode;

/* Runtime coverage counters, incremented by a backend when it executes an op. */
void ng_op_count_hit(uint16_t op);
uint64_t ng_op_hits(uint16_t op);
void ng_op_hits_reset(void);

#ifdef __cplusplus
}
#endif
#endif /* NG_OPS_H */
