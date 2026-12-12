/* ngl.h — NanoGLES software OpenGL ES 2.0 implementation.
 *
 * Every entry point has exactly the C signature of the GLES2 function it
 * implements (ngl_glClear == glClear), so the guest can route the stock
 * OpenGLES exports to it and the host tests can drive it and Apple's GLES2
 * through one function table. GL errors follow the spec; anything not
 * implemented sets an error and is logged through ngl_log, never faked.
 *
 * Types are spelled with plain C types matching Apple's gltypes.h ABI:
 * GLenum/GLbitfield/GLuint = unsigned int, GLint/GLsizei = int, GLboolean =
 * unsigned char, GLsizeiptr/GLintptr = long (pointer-sized on Apple targets).
 */
#ifndef NGL_H
#define NGL_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ngl_ctx ngl_ctx;

/* Context lifecycle. `share` may be NULL; otherwise objects (textures,
 * buffers, renderbuffers, framebuffers, shaders, programs) are shared. */
ngl_ctx *ngl_create(ngl_ctx *share);
void ngl_destroy(ngl_ctx *c);
void ngl_make_current(ngl_ctx *c);
ngl_ctx *ngl_current(void);

/* Thread-local current context hooks (guest: pthread_getspecific). Default is a
 * process-wide variable, adequate for the single-threaded host tests. */
void ngl_set_tls(void *(*get)(void), void (*set)(void *));

/* Diagnostics sink (guest: serial log). Called at most once per distinct
 * message key so a hot unimplemented path cannot flood the log. */
void ngl_set_log(void (*fn)(const char *msg));
/* Perf counters (P4 / AOT evaluation): clk returns the low 32 bits of a tick counter. */
void ngl_set_clock(unsigned (*clk)(void), unsigned ticks_per_us);
void ngl_perf_line(char *buf, int cap);
void ngl_logf_once(const char *key, const char *msg);

/* Drawable support for the EAGL layer: give the renderbuffer currently bound to
 * GL_RENDERBUFFER RGBA8 storage of w x h (what renderbufferStorage:fromDrawable:
 * does), and read a renderbuffer's pixels (bottom-up RGBA8, stride w*4). */
int ngl_rb_storage_drawable(ngl_ctx *c, int w, int h);
const uint8_t *ngl_rb_pixels(ngl_ctx *c, unsigned rb, int *w, int *h);
unsigned ngl_bound_renderbuffer(ngl_ctx *c);

/* Statistics for evidence: counts since context creation. */
/* clear_px: colour pixels written by glClear. rect_frags: fragments of triangles that are
 * halves of a screen-aligned rectangle with no perspective (what the 2D blitter could draw);
 * simple_frags: those of them whose fragment shader has at most NGL_SIMPLE_FS instructions. */
#define NGL_SIMPLE_FS 6
typedef struct ngl_stats { unsigned draws, triangles, fragments, shaded, discarded, compiles, compile_fail, links, link_fail;
                           unsigned long long clear_px, rect_frags, simple_frags; } ngl_stats;
ngl_stats ngl_get_stats(ngl_ctx *c);

/* Record a GL error in the current context (first error wins, as glGetError
 * reports). Used by the guest for entry points that are not implemented. */
void ngl_set_error(unsigned err);

/* Live bytes held by all ngl objects in this process (and the peak). */
unsigned long ngl_heap_bytes(unsigned long *peak);

/* The GLES2 API (plus the extensions Jet and QuartzCore import). */
#define NGL_API(ret, name, args) ret ngl_##name args;
#include "ngl_api.inc"
#undef NGL_API

#ifdef __cplusplus
}
#endif
#endif
