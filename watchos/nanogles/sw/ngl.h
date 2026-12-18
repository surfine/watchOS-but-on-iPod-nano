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
                           unsigned long long clear_px, rect_frags, simple_frags, hw_clear_px; } ngl_stats;
ngl_stats ngl_get_stats(ngl_ctx *c);

/* Optional 2D hardware (the nano 7 blitter). alloc gives zero-filled RGBA8 memory for
 * window-system drawables, or NULL to fall back to the heap; release frees it. fill writes
 * the 32-bit pixel value px (RGBA bytes in memory) into [x0,x1) x [y0,y1) of a w x h image
 * at base and returns 1, or returns 0 to leave the job to the CPU (memory it does not own).
 * Process-wide; set it before creating contexts. NULL removes it. */
typedef struct ngl_hw {
    void *(*alloc)(int w, int h);
    void (*release)(void *base);
    int (*fill)(void *base, int w, int h, int x0, int y0, int x1, int y1, uint32_t px);
} ngl_hw;
void ngl_set_hw(const ngl_hw *hw);

/* MBX offload of one opaque colour x texture quad (MBX-PLAN.md M2b). ngl fills the
 * descriptor for a draw that qualifies (ctex shader, level-0 bilinear clamp texture,
 * no blend/depth/stencil, full colour mask, one axis-aligned affine quad) and calls
 * ngl_mbx_draw. Corners: 0 (x0,y0) 1 (x1,y0) 2 (x0,y1) 3 (x1,y1) in window pixels.
 * The hook renders into its own target; with copy = 1 it writes the covered pixels
 * [cx0,cx1) x [cy0,cy1) into dst (RGBA bytes, stride dstride pixels) and returns 1, and
 * ngl skips the CPU raster. ngl_mbx_check > 0: ngl calls it with copy = 0, rasterizes
 * on the CPU as usual, then calls ngl_mbx_compare; the hook compares its pixels with dst. */
typedef struct ngl_mbx_quad {
    const uint8_t *tex; int tw, th;          /* level 0, RGBA bytes */
    float x0, y0, x1, y1;
    float u[4], v[4];
    uint8_t col[4][4];                       /* RGBA per corner */
    uint8_t *dst; int dw, dh, dstride;
    int cx0, cy0, cx1, cy1;
    int uv01;                                /* every u, v in [0,1] */
    unsigned tex_gen;                        /* tex's version: equal gen means equal pixels */
    unsigned cpu_us;                         /* check mode: CPU raster time of this draw */
} ngl_mbx_quad;
extern int (*ngl_mbx_draw)(const ngl_mbx_quad *q, int copy);
extern void (*ngl_mbx_compare)(const ngl_mbx_quad *q, int ring_changed);   /* ring: CPU pixels drawn just outside [cx0,cx1) x [cy0,cy1) */
extern int ngl_mbx_check;                   /* > 0: compare this many draws, CPU result kept */
extern int ngl_clearfast_disable;           /* probe "noclearfast": disable 32-bit full-mask clear fast path */
extern int ngl_blendfast_disable;           /* probe "noblendfast": disable GL_ONE/ONE_MINUS_SRC_ALPHA fast path */
extern unsigned long ngl_mbx_stats[4];      /* offered, drawn by MBX, rejected by the hook, compared */
extern int ngl_mbx_rej_enabled;             /* "mbxrej" probe: count why a draw is not offered to MBX */
extern unsigned long ngl_mbx_rej[16];       /* nohook, noctex, nolin, blend, depth, cmask, wrap, texsize,
                                               target, geom, clip, rect, tri, dup, corner, empty */
int ngl_mbx_rej_report(char *b, int cap);

/* Rectangle census line i (0 sorts; largest pixel count first), 0 when there is no line i. */
int ngl_rect_report(int i, char *buf, int cap);
int ngl_prog_report(int i, char *buf, int cap);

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
