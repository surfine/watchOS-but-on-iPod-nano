/* ngl.c — NanoGLES software OpenGL ES 2.0. See ngl.h.
 *
 * Correctness first: one code path for every draw (vertex shader on the ngsl VM
 * -> homogeneous clipping -> edge-function rasterizer with the top-left rule ->
 * perspective-correct varyings -> fragment shader -> stencil/depth -> blend ->
 * colour mask). Colour buffers are RGBA8, row 0 at the bottom (GL convention).
 *
 * Known, stated limits (each is logged when hit, never silently approximated):
 *  - texture LOD: no derivatives, so mipmapped minification samples level 0
 *    unless the shader passes an explicit LOD (vertex *Lod functions);
 *  - lines are 1 px wide; points are squares; no multisampling;
 *  - float/half-float and compressed textures are rejected with INVALID_ENUM.
 */
#include "ngl.h"
#include "ngsl.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* Heap accounting (F-017): every allocation ngl.c makes goes through these
 * wrappers, which keep an 8-byte size header, so ngl_heap_bytes() is the exact
 * live heap of all GL objects (textures, renderbuffers, buffers, programs...). */
static volatile long g_heap, g_heap_peak;
static void heap_add(long d) {
    long v = __atomic_add_fetch(&g_heap, d, __ATOMIC_RELAXED);
    if (v > g_heap_peak) g_heap_peak = v;
}
static void big_alloc_trace(size_t n, void *ra);
static void *ngl_xmalloc_ra(size_t n, void *ra) {
    size_t *p = (size_t *)malloc(n + 8); if (!p) return NULL;
    p[0] = n; heap_add((long)n); if (n >= 200000) big_alloc_trace(n, ra); return (char *)p + 8;
}
static void *ngl_xcalloc_ra(size_t a, size_t b, void *ra) {
    size_t n = a * b; size_t *p = (size_t *)calloc(1, n + 8); if (!p) return NULL;
    p[0] = n; heap_add((long)n); if (n >= 200000) big_alloc_trace(n, ra); return (char *)p + 8;
}
#define ngl_xmalloc(n) ngl_xmalloc_ra(n, __builtin_return_address(0))
#define ngl_xcalloc(a, b) ngl_xcalloc_ra(a, b, __builtin_return_address(0))
static void ngl_xfree(void *q) {
    if (!q) return; size_t *p = (size_t *)((char *)q - 8); heap_add(-(long)p[0]); free(p);
}
static void *ngl_xrealloc(void *q, size_t n) {
    if (!q) return ngl_xmalloc(n);
    size_t *p = (size_t *)((char *)q - 8); size_t old = p[0];
    size_t *np = (size_t *)realloc(p, n + 8); if (!np) return NULL;
    np[0] = n; heap_add((long)n - (long)old); return (char *)np + 8;
}
unsigned long ngl_heap_bytes(unsigned long *peak) { if (peak) *peak = (unsigned long)g_heap_peak; return (unsigned long)g_heap; }
#define malloc(n) ngl_xmalloc_ra(n, (void *)__func__)
#define calloc(a, b) ngl_xcalloc_ra(a, b, (void *)__func__)
#define realloc(q, n) ngl_xrealloc(q, n)
#define free(q) ngl_xfree(q)

/* ---- GL enums used here (values from Khronos gl2.h / Apple glext.h) */
#define GL_NO_ERROR 0
#define GL_INVALID_ENUM 0x0500
#define GL_INVALID_VALUE 0x0501
#define GL_INVALID_OPERATION 0x0502
#define GL_OUT_OF_MEMORY 0x0505
#define GL_INVALID_FRAMEBUFFER_OPERATION 0x0506
#define GL_POINTS 0
#define GL_LINES 1
#define GL_LINE_LOOP 2
#define GL_LINE_STRIP 3
#define GL_TRIANGLES 4
#define GL_TRIANGLE_STRIP 5
#define GL_TRIANGLE_FAN 6
#define GL_DEPTH_BUFFER_BIT 0x100
#define GL_STENCIL_BUFFER_BIT 0x400
#define GL_COLOR_BUFFER_BIT 0x4000
#define GL_ZERO 0
#define GL_ONE 1
#define GL_SRC_COLOR 0x0300
#define GL_ONE_MINUS_SRC_COLOR 0x0301
#define GL_SRC_ALPHA 0x0302
#define GL_ONE_MINUS_SRC_ALPHA 0x0303
#define GL_DST_ALPHA 0x0304
#define GL_ONE_MINUS_DST_ALPHA 0x0305
#define GL_DST_COLOR 0x0306
#define GL_ONE_MINUS_DST_COLOR 0x0307
#define GL_SRC_ALPHA_SATURATE 0x0308
#define GL_CONSTANT_COLOR 0x8001
#define GL_ONE_MINUS_CONSTANT_COLOR 0x8002
#define GL_CONSTANT_ALPHA 0x8003
#define GL_ONE_MINUS_CONSTANT_ALPHA 0x8004
#define GL_FUNC_ADD 0x8006
#define GL_MIN_EXT 0x8007
#define GL_MAX_EXT 0x8008
#define GL_FUNC_SUBTRACT 0x800A
#define GL_FUNC_REVERSE_SUBTRACT 0x800B
#define GL_ARRAY_BUFFER 0x8892
#define GL_ELEMENT_ARRAY_BUFFER 0x8893
#define GL_ARRAY_BUFFER_BINDING 0x8894
#define GL_ELEMENT_ARRAY_BUFFER_BINDING 0x8895
#define GL_STREAM_DRAW 0x88E0
#define GL_STATIC_DRAW 0x88E4
#define GL_DYNAMIC_DRAW 0x88E8
#define GL_BUFFER_SIZE 0x8764
#define GL_BUFFER_USAGE 0x8765
#define GL_BUFFER_ACCESS_OES 0x88BB
#define GL_BUFFER_MAPPED_OES 0x88BC
#define GL_BUFFER_MAP_POINTER_OES 0x88BD
#define GL_FRONT 0x0404
#define GL_BACK 0x0405
#define GL_FRONT_AND_BACK 0x0408
#define GL_TEXTURE_2D 0x0DE1
#define GL_CULL_FACE 0x0B44
#define GL_BLEND 0x0BE2
#define GL_DITHER 0x0BD0
#define GL_STENCIL_TEST 0x0B90
#define GL_DEPTH_TEST 0x0B71
#define GL_SCISSOR_TEST 0x0C11
#define GL_POLYGON_OFFSET_FILL 0x8037
#define GL_SAMPLE_ALPHA_TO_COVERAGE 0x809E
#define GL_SAMPLE_COVERAGE 0x80A0
#define GL_CW 0x0900
#define GL_CCW 0x0901
#define GL_LINE_WIDTH 0x0B21
#define GL_ALIASED_POINT_SIZE_RANGE 0x846D
#define GL_ALIASED_LINE_WIDTH_RANGE 0x846E
#define GL_CULL_FACE_MODE 0x0B45
#define GL_FRONT_FACE 0x0B46
#define GL_DEPTH_RANGE 0x0B70
#define GL_DEPTH_WRITEMASK 0x0B72
#define GL_DEPTH_CLEAR_VALUE 0x0B73
#define GL_DEPTH_FUNC 0x0B74
#define GL_STENCIL_CLEAR_VALUE 0x0B91
#define GL_STENCIL_FUNC 0x0B92
#define GL_STENCIL_FAIL 0x0B94
#define GL_STENCIL_PASS_DEPTH_FAIL 0x0B95
#define GL_STENCIL_PASS_DEPTH_PASS 0x0B96
#define GL_STENCIL_REF 0x0B97
#define GL_STENCIL_VALUE_MASK 0x0B93
#define GL_STENCIL_WRITEMASK 0x0B98
#define GL_STENCIL_BACK_FUNC 0x8800
#define GL_STENCIL_BACK_FAIL 0x8801
#define GL_STENCIL_BACK_PASS_DEPTH_FAIL 0x8802
#define GL_STENCIL_BACK_PASS_DEPTH_PASS 0x8803
#define GL_STENCIL_BACK_REF 0x8CA3
#define GL_STENCIL_BACK_VALUE_MASK 0x8CA4
#define GL_STENCIL_BACK_WRITEMASK 0x8CA5
#define GL_VIEWPORT 0x0BA2
#define GL_SCISSOR_BOX 0x0C10
#define GL_COLOR_CLEAR_VALUE 0x0C22
#define GL_COLOR_WRITEMASK 0x0C23
#define GL_UNPACK_ALIGNMENT 0x0CF5
#define GL_PACK_ALIGNMENT 0x0D05
#define GL_MAX_TEXTURE_SIZE 0x0D33
#define GL_MAX_VIEWPORT_DIMS 0x0D3A
#define GL_SUBPIXEL_BITS 0x0D50
#define GL_RED_BITS 0x0D52
#define GL_GREEN_BITS 0x0D53
#define GL_BLUE_BITS 0x0D54
#define GL_ALPHA_BITS 0x0D55
#define GL_DEPTH_BITS 0x0D56
#define GL_STENCIL_BITS 0x0D57
#define GL_POLYGON_OFFSET_UNITS 0x2A00
#define GL_POLYGON_OFFSET_FACTOR 0x8038
#define GL_TEXTURE_BINDING_2D 0x8069
#define GL_SAMPLE_BUFFERS 0x80A8
#define GL_SAMPLES 0x80A9
#define GL_SAMPLE_COVERAGE_VALUE 0x80AA
#define GL_SAMPLE_COVERAGE_INVERT 0x80AB
#define GL_NUM_COMPRESSED_TEXTURE_FORMATS 0x86A2
#define GL_COMPRESSED_TEXTURE_FORMATS 0x86A3
#define GL_GENERATE_MIPMAP_HINT 0x8192
#define GL_BYTE 0x1400
#define GL_UNSIGNED_BYTE 0x1401
#define GL_SHORT 0x1402
#define GL_UNSIGNED_SHORT 0x1403
#define GL_INT 0x1404
#define GL_UNSIGNED_INT 0x1405
#define GL_FLOAT 0x1406
#define GL_FIXED 0x140C
#define GL_DEPTH_COMPONENT 0x1902
#define GL_ALPHA 0x1906
#define GL_RGB 0x1907
#define GL_RGBA 0x1908
#define GL_LUMINANCE 0x1909
#define GL_LUMINANCE_ALPHA 0x190A
#define GL_BGRA_EXT 0x80E1
#define GL_UNSIGNED_SHORT_4_4_4_4 0x8033
#define GL_UNSIGNED_SHORT_5_5_5_1 0x8034
#define GL_UNSIGNED_SHORT_5_6_5 0x8363
#define GL_FRAGMENT_SHADER 0x8B30
#define GL_VERTEX_SHADER 0x8B31
#define GL_MAX_VERTEX_ATTRIBS 0x8869
#define GL_MAX_VERTEX_UNIFORM_VECTORS 0x8DFB
#define GL_MAX_VARYING_VECTORS 0x8DFC
#define GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS 0x8B4D
#define GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS 0x8B4C
#define GL_MAX_TEXTURE_IMAGE_UNITS 0x8872
#define GL_MAX_FRAGMENT_UNIFORM_VECTORS 0x8DFD
#define GL_SHADER_TYPE 0x8B4F
#define GL_DELETE_STATUS 0x8B80
#define GL_LINK_STATUS 0x8B82
#define GL_VALIDATE_STATUS 0x8B83
#define GL_ATTACHED_SHADERS 0x8B85
#define GL_ACTIVE_UNIFORMS 0x8B86
#define GL_ACTIVE_UNIFORM_MAX_LENGTH 0x8B87
#define GL_ACTIVE_ATTRIBUTES 0x8B89
#define GL_ACTIVE_ATTRIBUTE_MAX_LENGTH 0x8B8A
#define GL_SHADING_LANGUAGE_VERSION 0x8B8C
#define GL_CURRENT_PROGRAM 0x8B8D
#define GL_NEVER 0x0200
#define GL_LESS 0x0201
#define GL_EQUAL 0x0202
#define GL_LEQUAL 0x0203
#define GL_GREATER 0x0204
#define GL_NOTEQUAL 0x0205
#define GL_GEQUAL 0x0206
#define GL_ALWAYS 0x0207
#define GL_KEEP 0x1E00
#define GL_REPLACE 0x1E01
#define GL_INCR 0x1E02
#define GL_DECR 0x1E03
#define GL_INVERT 0x150A
#define GL_INCR_WRAP 0x8507
#define GL_DECR_WRAP 0x8508
#define GL_VENDOR 0x1F00
#define GL_RENDERER 0x1F01
#define GL_VERSION 0x1F02
#define GL_EXTENSIONS 0x1F03
#define GL_NEAREST 0x2600
#define GL_LINEAR 0x2601
#define GL_NEAREST_MIPMAP_NEAREST 0x2700
#define GL_LINEAR_MIPMAP_NEAREST 0x2701
#define GL_NEAREST_MIPMAP_LINEAR 0x2702
#define GL_LINEAR_MIPMAP_LINEAR 0x2703
#define GL_TEXTURE_MAG_FILTER 0x2800
#define GL_TEXTURE_MIN_FILTER 0x2801
#define GL_TEXTURE_WRAP_S 0x2802
#define GL_TEXTURE_WRAP_T 0x2803
#define GL_TEXTURE_MAX_LEVEL_APPLE 0x813D
#define GL_TEXTURE_MAX_ANISOTROPY_EXT 0x84FE
#define GL_TEXTURE 0x1702
#define GL_TEXTURE_CUBE_MAP 0x8513
#define GL_TEXTURE_BINDING_CUBE_MAP 0x8514
#define GL_TEXTURE_CUBE_MAP_POSITIVE_X 0x8515
#define GL_MAX_CUBE_MAP_TEXTURE_SIZE 0x851C
#define GL_TEXTURE0 0x84C0
#define GL_ACTIVE_TEXTURE 0x84E0
#define GL_REPEAT 0x2901
#define GL_CLAMP_TO_EDGE 0x812F
#define GL_MIRRORED_REPEAT 0x8370
#define GL_VERTEX_ATTRIB_ARRAY_ENABLED 0x8622
#define GL_VERTEX_ATTRIB_ARRAY_SIZE 0x8623
#define GL_VERTEX_ATTRIB_ARRAY_STRIDE 0x8624
#define GL_VERTEX_ATTRIB_ARRAY_TYPE 0x8625
#define GL_CURRENT_VERTEX_ATTRIB 0x8626
#define GL_VERTEX_ATTRIB_ARRAY_NORMALIZED 0x886A
#define GL_VERTEX_ATTRIB_ARRAY_POINTER 0x8645
#define GL_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING 0x889F
#define GL_IMPLEMENTATION_COLOR_READ_TYPE 0x8B9A
#define GL_IMPLEMENTATION_COLOR_READ_FORMAT 0x8B9B
#define GL_COMPILE_STATUS 0x8B81
#define GL_INFO_LOG_LENGTH 0x8B84
#define GL_SHADER_SOURCE_LENGTH 0x8B88
#define GL_SHADER_COMPILER 0x8DFA
#define GL_NUM_SHADER_BINARY_FORMATS 0x8DF9
#define GL_LOW_FLOAT 0x8DF0
#define GL_HIGH_INT 0x8DF5
#define GL_FRAMEBUFFER 0x8D40
#define GL_RENDERBUFFER 0x8D41
#define GL_RGBA4 0x8056
#define GL_RGB5_A1 0x8057
#define GL_RGB565 0x8D62
#define GL_RGB8_OES 0x8051
#define GL_RGBA8_OES 0x8058
#define GL_DEPTH_COMPONENT16 0x81A5
#define GL_DEPTH_COMPONENT24_OES 0x81A6
#define GL_STENCIL_INDEX8 0x8D48
#define GL_DEPTH24_STENCIL8_OES 0x88F0
#define GL_RENDERBUFFER_WIDTH 0x8D42
#define GL_RENDERBUFFER_HEIGHT 0x8D43
#define GL_RENDERBUFFER_INTERNAL_FORMAT 0x8D44
#define GL_RENDERBUFFER_RED_SIZE 0x8D50
#define GL_RENDERBUFFER_GREEN_SIZE 0x8D51
#define GL_RENDERBUFFER_BLUE_SIZE 0x8D52
#define GL_RENDERBUFFER_ALPHA_SIZE 0x8D53
#define GL_RENDERBUFFER_DEPTH_SIZE 0x8D54
#define GL_RENDERBUFFER_STENCIL_SIZE 0x8D55
#define GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE 0x8CD0
#define GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME 0x8CD1
#define GL_FRAMEBUFFER_ATTACHMENT_TEXTURE_LEVEL 0x8CD2
#define GL_FRAMEBUFFER_ATTACHMENT_TEXTURE_CUBE_MAP_FACE 0x8CD3
#define GL_COLOR_ATTACHMENT0 0x8CE0
#define GL_DEPTH_ATTACHMENT 0x8D00
#define GL_STENCIL_ATTACHMENT 0x8D20
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#define GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT 0x8CD6
#define GL_FRAMEBUFFER_INCOMPLETE_MISSING_ATTACHMENT 0x8CD7
#define GL_FRAMEBUFFER_INCOMPLETE_DIMENSIONS 0x8CD9
#define GL_FRAMEBUFFER_UNSUPPORTED 0x8CDD
#define GL_FRAMEBUFFER_BINDING 0x8CA6
#define GL_RENDERBUFFER_BINDING 0x8CA7
#define GL_MAX_RENDERBUFFER_SIZE 0x84E8
#define GL_VERTEX_ARRAY_BINDING_OES 0x85B5
#define GL_ALREADY_SIGNALED_APPLE 0x911A
#define GL_SYNC_GPU_COMMANDS_COMPLETE_APPLE 0x9117
#define GL_MAX_SAMPLES_APPLE 0x8D57
#define GL_WRITE_ONLY_OES 0x88B9
#define GL_MAP_WRITE_BIT_EXT 0x0002
#define GL_BLEND_COLOR_VALUE 0x8005
#define GL_BLEND_EQUATION_RGB 0x8009
#define GL_BLEND_EQUATION_ALPHA 0x883D
#define GL_BLEND_DST_RGB 0x80C8
#define GL_BLEND_SRC_RGB 0x80C9
#define GL_BLEND_DST_ALPHA 0x80CA
#define GL_BLEND_SRC_ALPHA 0x80CB

/* ------------------------------------------------------------- logging */
static void (*g_log)(const char *) = NULL;
void ngl_set_log(void (*fn)(const char *)) { g_log = fn; }
#define LOG_KEYS 256
static const char *g_logged[LOG_KEYS];
static int g_nlogged;
void ngl_logf_once(const char *key, const char *msg) {
    for (int i = 0; i < g_nlogged; i++) if (g_logged[i] == key || !strcmp(g_logged[i], key)) return;
    if (g_nlogged < LOG_KEYS) g_logged[g_nlogged++] = key;
    if (g_log) g_log(msg);
}

/* "[NGL] <tag> a b c d e" with decimal / hex numbers, for allocation traces */
static void ngl_log_nums(const char *tag, const long *v, const char *const *lab, int n) {
    if (!g_log) return;
    char b[200]; int k = 0;
    for (const char *q = "[NGL] "; *q; ) b[k++] = *q++;
    for (const char *q = tag; *q && k < 60; ) b[k++] = *q++;
    for (int i = 0; i < n && k < 180; i++) {
        b[k++] = ' ';
        for (const char *q = lab[i]; *q && k < 180; ) b[k++] = *q++;
        unsigned long u = (unsigned long)(v[i] < 0 ? -v[i] : v[i]); char d[16]; int m = 0;
        if (v[i] < 0) b[k++] = '-';
        do { d[m++] = (char)('0' + u % 10); u /= 10; } while (u && m < 15);
        while (m && k < 190) b[k++] = d[--m];
    }
    b[k] = 0; g_log(b);
}

static void big_alloc_trace(size_t n, void *fn) {   /* fn = __func__ of the allocating function */
    static int nb; if (nb++ >= 120 || !g_log) return;
    char b[160]; int k = 0;
    for (const char *q = "[NGL] bigalloc "; *q; ) b[k++] = *q++;
    for (const char *q = (const char *)fn; q && *q && k < 100; ) b[k++] = *q++;
    long v[2] = { (long)(n >> 10), (long)(g_heap >> 10) };
    const char *lab[2] = { " KB=", " heapKB=" };
    for (int i = 0; i < 2; i++) {
        for (const char *q = lab[i]; *q; ) b[k++] = *q++;
        unsigned long u = (unsigned long)v[i]; char d[16]; int m = 0;
        do { d[m++] = (char)('0' + u % 10); u /= 10; } while (u);
        while (m) b[k++] = d[--m];
    }
    b[k] = 0; g_log(b);
}

/* ------------------------------------------------------------- perf (P4 / AOT evaluation)
 * Global counters, all processes' contexts together.  Clock is supplied by the guest
 * (low 32 bits of a tick counter + ticks per microsecond); with no clock only counts
 * are kept.  Fragment shader time is sampled: one exec in 64 is timed on its own. */
static unsigned (*g_clk)(void);
static unsigned g_tpu = 1;
static struct {
    unsigned compiles, compile_us, src_bytes, shaders_live, shader_bytes_live, shader_bytes_peak;
    unsigned draws, draw_us, fs_exec, fs_sampled, fs_sample_us, vs_exec;
} g_pf;
void ngl_set_clock(unsigned (*clk)(void), unsigned ticks_per_us) { g_clk = clk; g_tpu = ticks_per_us ? ticks_per_us : 1; }
static unsigned pf_now(void) { return g_clk ? g_clk() : 0; }
static unsigned pf_us(unsigned t0) { return g_clk ? (g_clk() - t0) / g_tpu : 0; }
static unsigned sh_bytes(const ngsl_shader *s) {
    return s ? (unsigned)(sizeof *s + (unsigned)s->ncode * sizeof(ngsl_ins) + (unsigned)s->nregs * sizeof(float)
                 + (unsigned)(s->nattribs + s->nuniforms + s->nvaryings) * sizeof(ngsl_var)) : 0;
}
void ngl_perf_line(char *b, int cap) {   /* one line, no libc printf */
    static const char *const lab[] = { "compiles=", "compile_ms=", "srcKB=", "shaders=", "shaderKB=", "shaderKBpeak=",
                                       "draws=", "draw_ms=", "fs=", "fs_sampled=", "fs_sample_us=", "vs=" };
    unsigned v[] = { g_pf.compiles, g_pf.compile_us / 1000u, g_pf.src_bytes >> 10, g_pf.shaders_live, g_pf.shader_bytes_live >> 10,
                     g_pf.shader_bytes_peak >> 10, g_pf.draws, g_pf.draw_us / 1000u, g_pf.fs_exec, g_pf.fs_sampled, g_pf.fs_sample_us, g_pf.vs_exec };
    int k = 0;
    for (int i = 0; i < 12 && k < cap - 24; i++) {
        if (i) b[k++] = ' ';
        for (const char *q = lab[i]; *q && k < cap - 16; ) b[k++] = *q++;
        char d[12]; int m = 0; unsigned u = v[i];
        do { d[m++] = (char)('0' + u % 10); u /= 10; } while (u && m < 11);
        while (m && k < cap - 2) b[k++] = d[--m];
    }
    b[k] = 0;
}

/* NB05_PROF (NanoBridge NB-05): per fragment-program cost, to pick the AOT target by
 * measured cost. Fragments counted exactly; shader time sampled with the same 1/64
 * sampling as g_pf.fs_sample_us; whole-draw time attributed to the draw's FS program. */
#ifdef NB05_PROF
typedef struct nbp_t { uint64_t h; unsigned frags, sfr, sus, draws, dus; unsigned long long stk, ctk; } nbp_t;
static nbp_t g_nbp[64]; static int g_nnbp; static nbp_t *g_nbp_fs;
static nbp_t *nbp_get(uint64_t h) {
    for (int i = 0; i < g_nnbp; i++) if (g_nbp[i].h == h) return &g_nbp[i];
    if (g_nnbp < 64) { g_nbp[g_nnbp].h = h; return &g_nbp[g_nnbp++]; }
    return NULL;
}
/* Real-input trace (NB05_PROF builds): up to 128 fragments per program, register file before
 * and after, every texture sample (unit, kind, coord xyz, bias, lod, out rgba), return code.
 * ng_route writes them out; tools/replay.c replays them bit-exactly on the Mac / emulated ARM. */
#ifdef NB05_TRACE
#define NB05_TRACE_ON 1
#else
#define NB05_TRACE_ON 0
#endif
#define NB05_TRS 64
typedef struct nb05_tr { const ngsl_env *env; int n; float s[NB05_TRS][11]; } nb05_tr;
void (*ngl_fs_trace_hook)(uint64_t h, int nregs, const float *rin, const float *rout, int rc, int ns, const float *samp);
static unsigned char g_nbp_ntr[64];
static void nb05_tr_sample(void *u, int unit, int kind, const float *c, float bias, float lod, float out[4]) {
    nb05_tr *t = (nb05_tr *)u;
    t->env->sample(t->env->user, unit, kind, c, bias, lod, out);
    if (t->n < NB05_TRS) { float *q = t->s[t->n]; q[0] = (float)unit; q[1] = (float)kind; q[2] = c[0]; q[3] = c[1]; q[4] = kind ? c[2] : 0.f;
        q[5] = bias; q[6] = lod; q[7] = out[0]; q[8] = out[1]; q[9] = out[2]; q[10] = out[3]; }
    t->n++;
}
int ngl_shprof_line(int i, char *b, int cap) {
    if (i >= g_nnbp || cap < 120) return 0;
    const nbp_t *e = &g_nbp[i]; int k = 0;
    for (int s = 60; s >= 0; s -= 4) b[k++] = "0123456789abcdef"[(e->h >> s) & 15];
    /* stk: shader ticks over sampled fragments, ctk: ticks of an empty pf_now() pair at the
     * same samples (timer cost to subtract); tpu: ticks per microsecond */
    unsigned v[8] = { e->frags, e->sfr, e->sus, e->draws, e->dus, (unsigned)(e->stk >> 4), (unsigned)(e->ctk >> 4), g_tpu };
    static const char *const lab[8] = { " frags=", " sfr=", " sus=", " draws=", " dus=", " stk16=", " ctk16=", " tpu=" };
    for (int j = 0; j < 8; j++) {
        for (const char *q = lab[j]; *q; ) b[k++] = *q++;
        char t[12]; int m = 0; unsigned u = v[j];
        do { t[m++] = (char)('0' + u % 10); u /= 10; } while (u && m < 11);
        while (m) b[k++] = t[--m];
    }
    b[k] = 0; return 1;
}
#endif

/* ------------------------------------------------------------- objects */
#define MAX_UNITS 8
#define MAX_ATTRIBS 16
#define MAX_LEVELS 13

typedef struct tex {
    unsigned target;          /* 0 until first bind */
    uint8_t *img[6][MAX_LEVELS];
    int w[6][MAX_LEVELS], h[6][MAX_LEVELS];
    unsigned ifmt;
    unsigned min_f, mag_f, wrap_s, wrap_t;
    unsigned gen;             /* changes on every write to any level; unique across all textures */
} tex;
/* A texture's pixels may change through glTex(Sub)Image, glCopyTex(Sub)Image, glGenerateMipmap or by
 * rendering into it. Every such path calls tex_touch, so (gen) identifies one version of the pixels
 * and a consumer that cached a copy (the MBX offload) can tell when to copy again. */
static unsigned g_tex_epoch;
static void tex_touch(tex *t) { if (!++g_tex_epoch) ++g_tex_epoch; t->gen = g_tex_epoch; }

typedef struct rbuf {
    unsigned ifmt;
    int w, h;
    uint8_t *color;     /* RGBA8 */
    float *depth;
    uint8_t *stencil;
    /* F-017 lazy storage: a depth/stencil renderbuffer gets memory only when a draw tests or
     * writes it, or a partial clear needs it. Until then a whole-surface clear just records
     * its value here (the buffer is uniform), so 2D content never pays for depth/stencil. */
    int has_depth, has_sten;
    float dpend; uint8_t spend;
    int hwmem;          /* color came from g_hw->alloc */
} rbuf;
static const ngl_hw *g_hw;
void ngl_set_hw(const ngl_hw *hw) { g_hw = hw; }
static void rb_free_color(rbuf *r) {
    if (r->hwmem && g_hw && g_hw->release) g_hw->release(r->color); else free(r->color);
    r->color = NULL; r->hwmem = 0;
}

typedef struct buf { uint8_t *data; long size; unsigned usage; int mapped; } buf;

typedef struct cshader { ngsl_shader *s; int refs; } cshader;

typedef struct shd {
    unsigned type;
    char *src;
    cshader *cs;
    int delete_pending;
    int attach_count;
    char *log;
} shd;

typedef struct uent {   /* one active uniform */
    char name[72];      /* "foo" or "foo[0]" style handled by lookup */
    unsigned gltype;
    int count, esize;
    int loc;            /* first location */
    int voff[2];        /* register offset in vs / fs, -1 if absent */
    int store;          /* offset into prg->uvals */
} uent;

typedef struct aent { char name[64]; unsigned gltype; int loc; int vsoff; int nloc; int esize; } aent;
typedef struct vmap { int vs, fs, n; } vmap;

typedef struct prg {
    unsigned vs, fs;           /* attached shader names */
    int delete_pending;
    int linked, validated;
    char *log;
    char bind_names[MAX_ATTRIBS * 2][64]; int bind_locs[MAX_ATTRIBS * 2]; int nbind;
    cshader *lvs, *lfs;        /* linked executables (refcounted) */
    uent *u; int nu;
    float *uvals; int nuvals;
    int *locmap; int nlocs;    /* location -> uniform index; element = loc - u.loc */
    aent a[MAX_ATTRIBS]; int na;
    vmap vm[NGSL_MAX_IFACE]; int nvm;
    int nvary;                 /* floats of varying per vertex */
} prg;

typedef struct attach { unsigned type, name; int level; unsigned face; } attach;
typedef struct fbo { attach a[3]; } fbo;   /* 0 colour, 1 depth, 2 stencil */

typedef struct vattr {
    int enabled, size, stride, normalized;
    unsigned type, buffer;
    const void *ptr;
} vattr;
typedef struct vao { vattr at[MAX_ATTRIBS]; unsigned ebo; int exists; } vao;

/* name tables: dynamic arrays of pointers indexed by name */
typedef struct table { void **p; unsigned n; } table;
static void *tget(table *t, unsigned name) { return name && name < t->n ? t->p[name] : NULL; }
static int tset(table *t, unsigned name, void *v) {
    if (name >= t->n) {
        unsigned nn = t->n ? t->n : 16;
        while (nn <= name) nn *= 2;
        void **np = (void **)realloc(t->p, sizeof(void *) * nn);
        if (!np) return 0;
        memset(np + t->n, 0, sizeof(void *) * (nn - t->n));
        t->p = np; t->n = nn;
    }
    t->p[name] = v;
    return 1;
}
static unsigned tgen(table *t, unsigned *reserved) {
    unsigned i;
    for (i = 1; i < t->n; i++) if (!t->p[i] && !(reserved && reserved[i])) break;
    return i;
}

typedef struct share {
    int refs;
    table tex, buf, rb, fb, sp;   /* sp: shaders+programs share one namespace */
    unsigned char *sp_kind;       /* per name: 1 shader, 2 program */
    unsigned sp_kind_n;
    table gen_tex, gen_buf, gen_rb, gen_fb;  /* names generated but not yet bound */
} share;

struct ngl_ctx {
    share *sh;
    unsigned err;
    float clear_c[4], clear_d; int clear_s;
    int vp[4], sc[4];
    float dr[2];
    int en_blend, en_depth, en_stencil, en_scissor, en_cull, en_poff, en_dither, en_satc, en_sc;
    unsigned blend_src[2], blend_dst[2], blend_eq[2];   /* [0] rgb [1] alpha */
    float blend_c[4];
    unsigned depth_func; int depth_mask;
    unsigned st_func[2]; int st_ref[2]; unsigned st_vmask[2], st_wmask[2], st_fail[2], st_zfail[2], st_zpass[2];
    int cmask[4];
    unsigned cull_mode, front_face;
    float poff_factor, poff_units, line_width;
    unsigned active_unit;
    unsigned bound_tex[MAX_UNITS][2];  /* [0] 2D [1] cube */
    unsigned array_buffer;
    vao def_vao; unsigned cur_vao; table vaos;
    unsigned program;
    unsigned fbo, rbo;
    int pack_align, unpack_align;
    float gattr[MAX_ATTRIBS][4];
    unsigned hint_mipmap;
    ngl_stats st;
};

/* --------------------------------------------------------------- TLS */
static void *g_cur_plain;
static void *tls_get_plain(void) { return g_cur_plain; }
static void tls_set_plain(void *p) { g_cur_plain = p; }
static void *(*g_tls_get)(void) = tls_get_plain;
static void (*g_tls_set)(void *) = tls_set_plain;
void ngl_set_tls(void *(*get)(void), void (*set)(void *)) { g_tls_get = get; g_tls_set = set; }
void ngl_make_current(ngl_ctx *c) { g_tls_set(c); }
ngl_ctx *ngl_current(void) { return (ngl_ctx *)g_tls_get(); }

#define CTX(ret) ngl_ctx *C = ngl_current(); if (!C) { ngl_logf_once("nocur", "[NGL] GL call with no current context"); return ret; }
#define CTXV ngl_ctx *C = ngl_current(); if (!C) { ngl_logf_once("nocur", "[NGL] GL call with no current context"); return; }
static void seterr(ngl_ctx *C, unsigned e) { if (C->err == GL_NO_ERROR) C->err = e; }

/* ------------------------------------------------------------ helpers */
static long g_tex_live, g_tex_deleted, g_fb_live;
static void free_tex(tex *t) {
    if (!t) return;
    g_tex_live--; g_tex_deleted++;
    for (int f = 0; f < 6; f++) for (int l = 0; l < MAX_LEVELS; l++) free(t->img[f][l]);
    free(t);
}
static void free_rb(rbuf *r) { if (!r) return; rb_free_color(r); free(r->depth); free(r->stencil); free(r); }
static void cs_release(cshader *c) { if (c && --c->refs == 0) { g_pf.shaders_live--; g_pf.shader_bytes_live -= sh_bytes(c->s); ngsl_free(c->s); free(c); } }
static void free_prg(prg *p) {
    if (!p) return;
    free(p->log); cs_release(p->lvs); cs_release(p->lfs);
    free(p->u); free(p->uvals); free(p->locmap); free(p);
}
static void free_shd(shd *s) { if (!s) return; free(s->src); free(s->log); cs_release(s->cs); free(s); }
static int sp_kind(share *s, unsigned n) { return n < s->sp_kind_n ? s->sp_kind[n] : 0; }
static void sp_set_kind(share *s, unsigned n, int k) {
    if (n >= s->sp_kind_n) {
        unsigned nn = s->sp_kind_n ? s->sp_kind_n : 16;
        while (nn <= n) nn *= 2;
        unsigned char *np = (unsigned char *)realloc(s->sp_kind, nn);
        if (!np) return;
        memset(np + s->sp_kind_n, 0, nn - s->sp_kind_n);
        s->sp_kind = np; s->sp_kind_n = nn;
    }
    s->sp_kind[n] = (unsigned char)k;
}
static shd *get_shader(ngl_ctx *C, unsigned n) { return sp_kind(C->sh, n) == 1 ? (shd *)tget(&C->sh->sp, n) : NULL; }
static prg *get_program(ngl_ctx *C, unsigned n) { return sp_kind(C->sh, n) == 2 ? (prg *)tget(&C->sh->sp, n) : NULL; }
static vao *cur_vao(ngl_ctx *C) { return C->cur_vao ? (vao *)tget(&C->vaos, C->cur_vao) : &C->def_vao; }

ngl_ctx *ngl_create(ngl_ctx *shr) {
    ngl_ctx *C = (ngl_ctx *)calloc(1, sizeof *C);
    if (!C) return NULL;
    if (shr) { C->sh = shr->sh; C->sh->refs++; }
    else { C->sh = (share *)calloc(1, sizeof(share)); if (!C->sh) { free(C); return NULL; } C->sh->refs = 1; }
    C->clear_d = 1.f;
    C->dr[0] = 0; C->dr[1] = 1;
    C->en_dither = 1;
    C->blend_src[0] = C->blend_src[1] = GL_ONE; C->blend_dst[0] = C->blend_dst[1] = GL_ZERO;
    C->blend_eq[0] = C->blend_eq[1] = GL_FUNC_ADD;
    C->depth_func = GL_LESS; C->depth_mask = 1;
    for (int f = 0; f < 2; f++) {
        C->st_func[f] = GL_ALWAYS; C->st_vmask[f] = C->st_wmask[f] = 0xffffffffu;
        C->st_fail[f] = C->st_zfail[f] = C->st_zpass[f] = GL_KEEP;
    }
    for (int i = 0; i < 4; i++) C->cmask[i] = 1;
    C->cull_mode = GL_BACK; C->front_face = GL_CCW; C->line_width = 1;
    C->pack_align = C->unpack_align = 4;
    for (int i = 0; i < MAX_ATTRIBS; i++) { C->gattr[i][3] = 1; C->def_vao.at[i].size = 4; C->def_vao.at[i].type = GL_FLOAT; }
    C->def_vao.exists = 1;
    C->hint_mipmap = 0x1100; /* GL_DONT_CARE */
    return C;
}

void ngl_destroy(ngl_ctx *C) {
    if (!C) return;
    if (ngl_current() == C) ngl_make_current(NULL);
    share *s = C->sh;
    if (--s->refs == 0) {
        for (unsigned i = 0; i < s->tex.n; i++) free_tex((tex *)s->tex.p[i]);
        for (unsigned i = 0; i < s->buf.n; i++) { buf *b = (buf *)s->buf.p[i]; if (b) { free(b->data); free(b); } }
        for (unsigned i = 0; i < s->rb.n; i++) free_rb((rbuf *)s->rb.p[i]);
        for (unsigned i = 0; i < s->fb.n; i++) free(s->fb.p[i]);
        for (unsigned i = 0; i < s->sp.n; i++) {
            if (sp_kind(s, i) == 1) free_shd((shd *)s->sp.p[i]); else if (sp_kind(s, i) == 2) free_prg((prg *)s->sp.p[i]);
        }
        free(s->tex.p); free(s->buf.p); free(s->rb.p); free(s->fb.p); free(s->sp.p); free(s->sp_kind);
        free(s->gen_tex.p); free(s->gen_buf.p); free(s->gen_rb.p); free(s->gen_fb.p);
        free(s);
    }
    for (unsigned i = 0; i < C->vaos.n; i++) free(C->vaos.p[i]);
    free(C->vaos.p);
    free(C);
}

ngl_stats ngl_get_stats(ngl_ctx *C) { return C->st; }
void ngl_set_error(unsigned e) { ngl_ctx *C = ngl_current(); if (C) seterr(C, e); }

/* ---------------------------------------------------------------- errors */
unsigned ngl_glGetError(void) { CTX(GL_NO_ERROR) unsigned e = C->err; C->err = GL_NO_ERROR; return e; }

/* -------------------------------------------------------- simple state */
void ngl_glClearColor(float r, float g, float b, float a) {
    CTXV
    float v[4] = { r, g, b, a };
    for (int i = 0; i < 4; i++) C->clear_c[i] = v[i] < 0 ? 0 : v[i] > 1 ? 1 : v[i];
}
void ngl_glClearDepthf(float d) { CTXV C->clear_d = d < 0 ? 0 : d > 1 ? 1 : d; }
void ngl_glClearStencil(int s) { CTXV C->clear_s = s; }
void ngl_glColorMask(unsigned char r, unsigned char g, unsigned char b, unsigned char a) { CTXV C->cmask[0] = r != 0; C->cmask[1] = g != 0; C->cmask[2] = b != 0; C->cmask[3] = a != 0; }
void ngl_glDepthMask(unsigned char f) { CTXV C->depth_mask = f != 0; }
static int valid_func(unsigned f) { return f >= GL_NEVER && f <= GL_ALWAYS; }
void ngl_glDepthFunc(unsigned f) { CTXV if (!valid_func(f)) { seterr(C, GL_INVALID_ENUM); return; } C->depth_func = f; }
void ngl_glDepthRangef(float n, float f) { CTXV C->dr[0] = n < 0 ? 0 : n > 1 ? 1 : n; C->dr[1] = f < 0 ? 0 : f > 1 ? 1 : f; }
void ngl_glViewport(int x, int y, int w, int h) {
    CTXV if (w < 0 || h < 0) { seterr(C, GL_INVALID_VALUE); return; }
    if (w > 4096) w = 4096; if (h > 4096) h = 4096;
    C->vp[0] = x; C->vp[1] = y; C->vp[2] = w; C->vp[3] = h;
}
void ngl_glScissor(int x, int y, int w, int h) {
    CTXV if (w < 0 || h < 0) { seterr(C, GL_INVALID_VALUE); return; }
    C->sc[0] = x; C->sc[1] = y; C->sc[2] = w; C->sc[3] = h;
}
void ngl_glCullFace(unsigned m) { CTXV if (m != GL_FRONT && m != GL_BACK && m != GL_FRONT_AND_BACK) { seterr(C, GL_INVALID_ENUM); return; } C->cull_mode = m; }
void ngl_glFrontFace(unsigned m) { CTXV if (m != GL_CW && m != GL_CCW) { seterr(C, GL_INVALID_ENUM); return; } C->front_face = m; }
void ngl_glLineWidth(float w) { CTXV if (w <= 0) { seterr(C, GL_INVALID_VALUE); return; } C->line_width = w; }
void ngl_glPolygonOffset(float f, float u) { CTXV C->poff_factor = f; C->poff_units = u; }
void ngl_glSampleCoverage(float v, unsigned char inv) { CTXV (void)v; (void)inv; }
void ngl_glHint(unsigned t, unsigned m) {
    CTXV
    if (m != 0x1100 && m != 0x1101 && m != 0x1102) { seterr(C, GL_INVALID_ENUM); return; }
    if (t == GL_GENERATE_MIPMAP_HINT) C->hint_mipmap = m;
    else if (t != 0x8B8B /* FRAGMENT_SHADER_DERIVATIVE_HINT_OES */) seterr(C, GL_INVALID_ENUM);
}
static int *cap_ptr(ngl_ctx *C, unsigned cap) {
    switch (cap) {
    case GL_BLEND: return &C->en_blend; case GL_DEPTH_TEST: return &C->en_depth; case GL_STENCIL_TEST: return &C->en_stencil;
    case GL_SCISSOR_TEST: return &C->en_scissor; case GL_CULL_FACE: return &C->en_cull; case GL_POLYGON_OFFSET_FILL: return &C->en_poff;
    case GL_DITHER: return &C->en_dither; case GL_SAMPLE_ALPHA_TO_COVERAGE: return &C->en_satc; case GL_SAMPLE_COVERAGE: return &C->en_sc;
    }
    return NULL;
}
void ngl_glEnable(unsigned cap) { CTXV int *p = cap_ptr(C, cap); if (!p) { seterr(C, GL_INVALID_ENUM); return; } *p = 1; }
void ngl_glDisable(unsigned cap) { CTXV int *p = cap_ptr(C, cap); if (!p) { seterr(C, GL_INVALID_ENUM); return; } *p = 0; }
unsigned char ngl_glIsEnabled(unsigned cap) { CTX(0) int *p = cap_ptr(C, cap); if (!p) { seterr(C, GL_INVALID_ENUM); return 0; } return (unsigned char)*p; }

static int valid_bfactor(unsigned f, int is_dst) {
    switch (f) {
    case GL_ZERO: case GL_ONE: case GL_SRC_COLOR: case GL_ONE_MINUS_SRC_COLOR: case GL_SRC_ALPHA: case GL_ONE_MINUS_SRC_ALPHA:
    case GL_DST_ALPHA: case GL_ONE_MINUS_DST_ALPHA: case GL_DST_COLOR: case GL_ONE_MINUS_DST_COLOR:
    case GL_CONSTANT_COLOR: case GL_ONE_MINUS_CONSTANT_COLOR: case GL_CONSTANT_ALPHA: case GL_ONE_MINUS_CONSTANT_ALPHA: return 1;
    case GL_SRC_ALPHA_SATURATE: return 1;   /* Apple's GLES2 accepts it as a destination factor too (measured) */
    }
    return 0;
}
void ngl_glBlendFuncSeparate(unsigned sr, unsigned dr, unsigned sa, unsigned da) {
    CTXV
    if (!valid_bfactor(sr, 0) || !valid_bfactor(dr, 1) || !valid_bfactor(sa, 0) || !valid_bfactor(da, 1)) { seterr(C, GL_INVALID_ENUM); return; }
    C->blend_src[0] = sr; C->blend_dst[0] = dr; C->blend_src[1] = sa; C->blend_dst[1] = da;
}
void ngl_glBlendFunc(unsigned s, unsigned d) { ngl_glBlendFuncSeparate(s, d, s, d); }
static int valid_beq(unsigned e) { return e == GL_FUNC_ADD || e == GL_FUNC_SUBTRACT || e == GL_FUNC_REVERSE_SUBTRACT || e == GL_MIN_EXT || e == GL_MAX_EXT; }
void ngl_glBlendEquationSeparate(unsigned a, unsigned b) { CTXV if (!valid_beq(a) || !valid_beq(b)) { seterr(C, GL_INVALID_ENUM); return; } C->blend_eq[0] = a; C->blend_eq[1] = b; }
void ngl_glBlendEquation(unsigned e) { ngl_glBlendEquationSeparate(e, e); }
void ngl_glBlendColor(float r, float g, float b, float a) {
    CTXV float v[4] = { r, g, b, a };
    for (int i = 0; i < 4; i++) C->blend_c[i] = v[i] < 0 ? 0 : v[i] > 1 ? 1 : v[i];
}
static int valid_sop(unsigned o) { return o == GL_KEEP || o == GL_ZERO || o == GL_REPLACE || o == GL_INCR || o == GL_DECR || o == GL_INVERT || o == GL_INCR_WRAP || o == GL_DECR_WRAP; }
void ngl_glStencilFuncSeparate(unsigned face, unsigned func, int ref, unsigned mask) {
    CTXV
    if (!valid_func(func) || (face != GL_FRONT && face != GL_BACK && face != GL_FRONT_AND_BACK)) { seterr(C, GL_INVALID_ENUM); return; }
    for (int f = 0; f < 2; f++) if (face == GL_FRONT_AND_BACK || (f == 0 ? face == GL_FRONT : face == GL_BACK)) { C->st_func[f] = func; C->st_ref[f] = ref; C->st_vmask[f] = mask; }
}
void ngl_glStencilFunc(unsigned func, int ref, unsigned mask) { ngl_glStencilFuncSeparate(GL_FRONT_AND_BACK, func, ref, mask); }
void ngl_glStencilMaskSeparate(unsigned face, unsigned mask) {
    CTXV
    if (face != GL_FRONT && face != GL_BACK && face != GL_FRONT_AND_BACK) { seterr(C, GL_INVALID_ENUM); return; }
    for (int f = 0; f < 2; f++) if (face == GL_FRONT_AND_BACK || (f == 0 ? face == GL_FRONT : face == GL_BACK)) C->st_wmask[f] = mask;
}
void ngl_glStencilMask(unsigned mask) { ngl_glStencilMaskSeparate(GL_FRONT_AND_BACK, mask); }
void ngl_glStencilOpSeparate(unsigned face, unsigned sf, unsigned zf, unsigned zp) {
    CTXV
    if (!valid_sop(sf) || !valid_sop(zf) || !valid_sop(zp) || (face != GL_FRONT && face != GL_BACK && face != GL_FRONT_AND_BACK)) { seterr(C, GL_INVALID_ENUM); return; }
    for (int f = 0; f < 2; f++) if (face == GL_FRONT_AND_BACK || (f == 0 ? face == GL_FRONT : face == GL_BACK)) { C->st_fail[f] = sf; C->st_zfail[f] = zf; C->st_zpass[f] = zp; }
}
void ngl_glStencilOp(unsigned sf, unsigned zf, unsigned zp) { ngl_glStencilOpSeparate(GL_FRONT_AND_BACK, sf, zf, zp); }
void ngl_glPixelStorei(unsigned pname, int v) {
    CTXV
    if (v != 1 && v != 2 && v != 4 && v != 8) { seterr(C, GL_INVALID_VALUE); return; }
    if (pname == GL_PACK_ALIGNMENT) C->pack_align = v; else if (pname == GL_UNPACK_ALIGNMENT) C->unpack_align = v; else seterr(C, GL_INVALID_ENUM);
}
void ngl_glFlush(void) { CTXV (void)C; }
void ngl_glFinish(void) { CTXV (void)C; }
void ngl_glReleaseShaderCompiler(void) { CTXV (void)C; }

/* --------------------------------------------------------------- buffers */
void ngl_glGenBuffers(int n, unsigned *out) {
    CTXV if (n < 0) { seterr(C, GL_INVALID_VALUE); return; }
    for (int i = 0; i < n; i++) {
        unsigned nm = 1;
        while ((nm < C->sh->buf.n && C->sh->buf.p[nm]) || tget(&C->sh->gen_buf, nm)) nm++;
        tset(&C->sh->gen_buf, nm, (void *)1);
        out[i] = nm;
    }
}
static buf *buf_obj(ngl_ctx *C, unsigned n, int create) {
    buf *b = (buf *)tget(&C->sh->buf, n);
    if (!b && create && n) { b = (buf *)calloc(1, sizeof *b); if (b) { tset(&C->sh->buf, n, b); tset(&C->sh->gen_buf, n, NULL); b->usage = GL_STATIC_DRAW; } }
    return b;
}
void ngl_glBindBuffer(unsigned target, unsigned name) {
    CTXV
    if (target != GL_ARRAY_BUFFER && target != GL_ELEMENT_ARRAY_BUFFER) { seterr(C, GL_INVALID_ENUM); return; }
    if (name) buf_obj(C, name, 1);
    if (target == GL_ARRAY_BUFFER) C->array_buffer = name; else cur_vao(C)->ebo = name;
}
static buf *bound_buf(ngl_ctx *C, unsigned target) {
    if (target == GL_ARRAY_BUFFER) return buf_obj(C, C->array_buffer, 0);
    if (target == GL_ELEMENT_ARRAY_BUFFER) return buf_obj(C, cur_vao(C)->ebo, 0);
    return NULL;
}
void ngl_glBufferData(unsigned target, long size, const void *data, unsigned usage) {
    CTXV
    if (target != GL_ARRAY_BUFFER && target != GL_ELEMENT_ARRAY_BUFFER) { seterr(C, GL_INVALID_ENUM); return; }
    if (usage != GL_STREAM_DRAW && usage != GL_STATIC_DRAW && usage != GL_DYNAMIC_DRAW) { seterr(C, GL_INVALID_ENUM); return; }
    if (size < 0) { seterr(C, GL_INVALID_VALUE); return; }
    buf *b = bound_buf(C, target);
    if (!b) { seterr(C, GL_INVALID_OPERATION); return; }
    /* F-017: Jet reserves large dynamic buffers with data == NULL and fills
     * them sparsely. calloc of a large block maps zero-fill-on-demand pages, so
     * untouched parts cost no RAM; never memset them (that commits every page). */
    uint8_t *nd = data ? (uint8_t *)malloc(size ? (size_t)size : 1) : (uint8_t *)calloc(size ? (size_t)size : 1, 1);
    if (!nd) { seterr(C, GL_OUT_OF_MEMORY); return; }
    if (data) memcpy(nd, data, (size_t)size);
    free(b->data); b->data = nd; b->size = size; b->usage = usage; b->mapped = 0;
}
void ngl_glBufferSubData(unsigned target, long off, long size, const void *data) {
    CTXV
    if (target != GL_ARRAY_BUFFER && target != GL_ELEMENT_ARRAY_BUFFER) { seterr(C, GL_INVALID_ENUM); return; }
    buf *b = bound_buf(C, target);
    if (!b) { seterr(C, GL_INVALID_OPERATION); return; }
    if (off < 0 || size < 0 || off + size > b->size) { seterr(C, GL_INVALID_VALUE); return; }
    if (data && size) memcpy(b->data + off, data, (size_t)size);
}
void ngl_glDeleteBuffers(int n, const unsigned *names) {
    CTXV if (n < 0) { seterr(C, GL_INVALID_VALUE); return; }
    for (int i = 0; i < n; i++) {
        unsigned nm = names[i];
        buf *b = buf_obj(C, nm, 0);
        tset(&C->sh->gen_buf, nm, NULL);
        if (!b) continue;
        if (C->array_buffer == nm) C->array_buffer = 0;
        vao *v = cur_vao(C);
        if (v->ebo == nm) v->ebo = 0;
        for (int a = 0; a < MAX_ATTRIBS; a++) if (v->at[a].buffer == nm) v->at[a].buffer = 0;
        free(b->data); free(b);
        tset(&C->sh->buf, nm, NULL);
    }
}
unsigned char ngl_glIsBuffer(unsigned n) { CTX(0) return buf_obj(C, n, 0) != NULL; }
void ngl_glGetBufferParameteriv(unsigned target, unsigned pname, int *p) {
    CTXV buf *b = bound_buf(C, target);
    if (!b) { seterr(C, target == GL_ARRAY_BUFFER || target == GL_ELEMENT_ARRAY_BUFFER ? GL_INVALID_OPERATION : GL_INVALID_ENUM); return; }
    if (pname == GL_BUFFER_SIZE) *p = (int)b->size;
    else if (pname == GL_BUFFER_USAGE) *p = (int)b->usage;
    else if (pname == GL_BUFFER_ACCESS_OES) *p = GL_WRITE_ONLY_OES;
    else if (pname == GL_BUFFER_MAPPED_OES) *p = b->mapped;
    else seterr(C, GL_INVALID_ENUM);
}
void *ngl_glMapBufferOES(unsigned target, unsigned access) {
    CTX(NULL) buf *b = bound_buf(C, target);
    if (access != GL_WRITE_ONLY_OES) { seterr(C, GL_INVALID_ENUM); return NULL; }
    if (!b || b->mapped) { seterr(C, GL_INVALID_OPERATION); return NULL; }
    b->mapped = 1;
    return b->data;
}
unsigned char ngl_glUnmapBufferOES(unsigned target) {
    CTX(0) buf *b = bound_buf(C, target);
    if (!b || !b->mapped) { seterr(C, GL_INVALID_OPERATION); return 0; }
    b->mapped = 0;
    return 1;
}
void ngl_glGetBufferPointervOES(unsigned target, unsigned pname, void **params) {
    CTXV buf *b = bound_buf(C, target);
    if (pname != GL_BUFFER_MAP_POINTER_OES) { seterr(C, GL_INVALID_ENUM); return; }
    if (!b) { seterr(C, GL_INVALID_OPERATION); return; }
    *params = b->mapped ? b->data : NULL;
}
void *ngl_glMapBufferRangeEXT(unsigned target, long off, long len, unsigned access) {
    CTX(NULL) buf *b = bound_buf(C, target);
    if (!b || b->mapped) { seterr(C, GL_INVALID_OPERATION); return NULL; }
    if (off < 0 || len < 0 || off + len > b->size || (access & 3) == 0) { seterr(C, GL_INVALID_VALUE); return NULL; }
    b->mapped = 1;
    return b->data + off;
}
void ngl_glFlushMappedBufferRangeEXT(unsigned target, long off, long len) {
    CTXV buf *b = bound_buf(C, target);
    if (!b || !b->mapped) { seterr(C, GL_INVALID_OPERATION); return; }
    (void)off; (void)len;   /* storage is the mapping itself: nothing to flush */
}

/* ----------------------------------------------------------- sync/misc */
static int g_sync_dummy[64]; static int g_sync_next;
void *ngl_glFenceSyncAPPLE(unsigned cond, unsigned flags) {
    CTX(NULL)
    if (cond != GL_SYNC_GPU_COMMANDS_COMPLETE_APPLE) { seterr(C, GL_INVALID_ENUM); return NULL; }
    if (flags) { seterr(C, GL_INVALID_VALUE); return NULL; }
    void *s = &g_sync_dummy[g_sync_next++ & 63];
    return s;
}
unsigned char ngl_glIsSyncAPPLE(void *s) { CTX(0) return s >= (void *)g_sync_dummy && s < (void *)(g_sync_dummy + 64); }
void ngl_glDeleteSyncAPPLE(void *s) { CTXV (void)s; }
unsigned ngl_glClientWaitSyncAPPLE(void *s, unsigned f, uint64_t t) { CTX(0) (void)s; (void)f; (void)t; return GL_ALREADY_SIGNALED_APPLE; }
void ngl_glWaitSyncAPPLE(void *s, unsigned f, uint64_t t) { CTXV (void)s; (void)f; (void)t; }
void ngl_glDiscardFramebufferEXT(unsigned target, int n, const unsigned *att) {
    CTXV if (target != GL_FRAMEBUFFER) { seterr(C, GL_INVALID_ENUM); return; }
    if (n < 0) { seterr(C, GL_INVALID_VALUE); return; }
    (void)att;   /* contents become undefined; keeping them is a valid implementation */
}
void ngl_glLabelObjectEXT(unsigned t, unsigned o, int l, const char *s) { CTXV (void)C; (void)t; (void)o; (void)l; (void)s; }
void ngl_glInsertEventMarkerEXT(int l, const char *m) { CTXV (void)C; (void)l; (void)m; }
void ngl_glPushGroupMarkerEXT(int l, const char *m) { CTXV (void)C; (void)l; (void)m; }
void ngl_glPopGroupMarkerEXT(void) { CTXV (void)C; }

/* ------------------------------------------------------------------ VAO */
void ngl_glGenVertexArraysOES(int n, unsigned *out) {
    CTXV if (n < 0) { seterr(C, GL_INVALID_VALUE); return; }
    for (int i = 0; i < n; i++) {
        unsigned nm = tgen(&C->vaos, NULL);
        vao *v = (vao *)calloc(1, sizeof *v);
        if (!v || !tset(&C->vaos, nm, v)) { free(v); seterr(C, GL_OUT_OF_MEMORY); return; }
        for (int a = 0; a < MAX_ATTRIBS; a++) { v->at[a].size = 4; v->at[a].type = GL_FLOAT; }
        out[i] = nm;
    }
}
void ngl_glBindVertexArrayOES(unsigned n) {
    CTXV if (n && !tget(&C->vaos, n)) { seterr(C, GL_INVALID_OPERATION); return; }
    if (n) ((vao *)tget(&C->vaos, n))->exists = 1;
    C->cur_vao = n;
}
void ngl_glDeleteVertexArraysOES(int n, const unsigned *names) {
    CTXV if (n < 0) { seterr(C, GL_INVALID_VALUE); return; }
    for (int i = 0; i < n; i++) {
        vao *v = (vao *)tget(&C->vaos, names[i]);
        if (!v) continue;
        if (C->cur_vao == names[i]) C->cur_vao = 0;
        free(v); tset(&C->vaos, names[i], NULL);
    }
}
unsigned char ngl_glIsVertexArrayOES(unsigned n) { CTX(0) vao *v = (vao *)tget(&C->vaos, n); return v && v->exists; }

/* -------------------------------------------------------------- textures */
static tex *tex_obj(ngl_ctx *C, unsigned n) { return (tex *)tget(&C->sh->tex, n); }
void ngl_glGenTextures(int n, unsigned *out) {
    CTXV if (n < 0) { seterr(C, GL_INVALID_VALUE); return; }
    for (int i = 0; i < n; i++) {
        unsigned nm = 1;
        while ((nm < C->sh->tex.n && C->sh->tex.p[nm]) || tget(&C->sh->gen_tex, nm)) nm++;
        tset(&C->sh->gen_tex, nm, (void *)1);
        out[i] = nm;
    }
}
void ngl_glActiveTexture(unsigned t) {
    CTXV if (t < GL_TEXTURE0 || t >= GL_TEXTURE0 + MAX_UNITS) { seterr(C, GL_INVALID_ENUM); return; }
    C->active_unit = t - GL_TEXTURE0;
}
void ngl_glBindTexture(unsigned target, unsigned n) {
    CTXV
    if (target != GL_TEXTURE_2D && target != GL_TEXTURE_CUBE_MAP) { seterr(C, GL_INVALID_ENUM); return; }
    if (n) {
        tex *t = tex_obj(C, n);
        if (!t) {
            t = (tex *)calloc(1, sizeof *t);
            if (t) g_tex_live++;
            if (!t || !tset(&C->sh->tex, n, t)) { free(t); seterr(C, GL_OUT_OF_MEMORY); return; }
            tset(&C->sh->gen_tex, n, NULL);
            t->min_f = GL_NEAREST_MIPMAP_LINEAR; t->mag_f = GL_LINEAR; t->wrap_s = t->wrap_t = GL_REPEAT;
            t->ifmt = GL_RGBA;
        }
        if (t->target && t->target != target) { seterr(C, GL_INVALID_OPERATION); return; }
        t->target = target;
    }
    C->bound_tex[C->active_unit][target == GL_TEXTURE_CUBE_MAP] = n;
}
void ngl_glDeleteTextures(int n, const unsigned *names) {
    CTXV if (n < 0) { seterr(C, GL_INVALID_VALUE); return; }
    for (int i = 0; i < n; i++) {
        unsigned nm = names[i];
        tset(&C->sh->gen_tex, nm, NULL);
        tex *t = tex_obj(C, nm);
        if (!t) continue;
        for (int u = 0; u < MAX_UNITS; u++) for (int k = 0; k < 2; k++) if (C->bound_tex[u][k] == nm) C->bound_tex[u][k] = 0;
        /* detach from the bound framebuffer (spec: only the currently bound one) */
        fbo *f = (fbo *)tget(&C->sh->fb, C->fbo);
        if (f) for (int a = 0; a < 3; a++) if (f->a[a].type == GL_TEXTURE && f->a[a].name == nm) memset(&f->a[a], 0, sizeof f->a[a]);
        free_tex(t);
        tset(&C->sh->tex, nm, NULL);
    }
}
unsigned char ngl_glIsTexture(unsigned n) { CTX(0) tex *t = tex_obj(C, n); return t && t->target; }

static int tex_target_face(unsigned target, unsigned *bind_target, int *face) {
    if (target == GL_TEXTURE_2D) { *bind_target = GL_TEXTURE_2D; *face = 0; return 1; }
    if (target >= GL_TEXTURE_CUBE_MAP_POSITIVE_X && target < GL_TEXTURE_CUBE_MAP_POSITIVE_X + 6) {
        *bind_target = GL_TEXTURE_CUBE_MAP; *face = (int)(target - GL_TEXTURE_CUBE_MAP_POSITIVE_X); return 1;
    }
    return 0;
}
static tex *bound_tex(ngl_ctx *C, unsigned bind_target) { return tex_obj(C, C->bound_tex[C->active_unit][bind_target == GL_TEXTURE_CUBE_MAP]); }

/* bytes per pixel of client data, 0 = unsupported combination */
static int client_bpp(unsigned fmt, unsigned type) {
    if (type == GL_UNSIGNED_BYTE) {
        switch (fmt) { case GL_RGBA: case GL_BGRA_EXT: return 4; case GL_RGB: return 3; case GL_LUMINANCE_ALPHA: return 2; case GL_LUMINANCE: case GL_ALPHA: return 1; }
        return 0;
    }
    if (type == GL_UNSIGNED_SHORT_5_6_5) return fmt == GL_RGB ? 2 : 0;
    if (type == GL_UNSIGNED_SHORT_4_4_4_4 || type == GL_UNSIGNED_SHORT_5_5_5_1) return fmt == GL_RGBA ? 2 : 0;
    return 0;
}
static void unpack_px(unsigned fmt, unsigned type, const uint8_t *s, uint8_t *d) {
    if (type == GL_UNSIGNED_BYTE) {
        switch (fmt) {
        case GL_RGBA: d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; d[3] = s[3]; return;
        case GL_BGRA_EXT: d[0] = s[2]; d[1] = s[1]; d[2] = s[0]; d[3] = s[3]; return;
        case GL_RGB: d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; d[3] = 255; return;
        case GL_LUMINANCE_ALPHA: d[0] = d[1] = d[2] = s[0]; d[3] = s[1]; return;
        case GL_LUMINANCE: d[0] = d[1] = d[2] = s[0]; d[3] = 255; return;
        case GL_ALPHA: d[0] = d[1] = d[2] = 0; d[3] = s[0]; return;
        }
    }
    unsigned v = (unsigned)s[0] | ((unsigned)s[1] << 8);
    if (type == GL_UNSIGNED_SHORT_5_6_5) {
        unsigned r = v >> 11, g = (v >> 5) & 63, b = v & 31;
        d[0] = (uint8_t)((r * 255 + 15) / 31); d[1] = (uint8_t)((g * 255 + 31) / 63); d[2] = (uint8_t)((b * 255 + 15) / 31); d[3] = 255;
    } else if (type == GL_UNSIGNED_SHORT_4_4_4_4) {
        d[0] = (uint8_t)((v >> 12) * 17); d[1] = (uint8_t)(((v >> 8) & 15) * 17); d[2] = (uint8_t)(((v >> 4) & 15) * 17); d[3] = (uint8_t)((v & 15) * 17);
    } else {
        unsigned r = v >> 11, g = (v >> 6) & 31, b = (v >> 1) & 31;
        d[0] = (uint8_t)((r * 255 + 15) / 31); d[1] = (uint8_t)((g * 255 + 15) / 31); d[2] = (uint8_t)((b * 255 + 15) / 31); d[3] = (v & 1) ? 255 : 0;
    }
}
static void copy_in(ngl_ctx *C, uint8_t *dst, int dstride, int w, int h, unsigned fmt, unsigned type, const void *pixels) {
    int bpp = client_bpp(fmt, type);
    long row = (long)w * bpp;
    long stride = (row + C->unpack_align - 1) / C->unpack_align * C->unpack_align;
    const uint8_t *src = (const uint8_t *)pixels;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) unpack_px(fmt, type, src + y * stride + (long)x * bpp, dst + (long)y * dstride + x * 4);
}
static int is_pot(int v) { return v > 0 && (v & (v - 1)) == 0; }

void ngl_glTexImage2D(unsigned target, int level, int ifmt, int w, int h, int border, unsigned fmt, unsigned type, const void *pixels) {
    CTXV
    unsigned bt; int face;
    if (!tex_target_face(target, &bt, &face)) { seterr(C, GL_INVALID_ENUM); return; }
    if (type == GL_FLOAT || type == 0x8D61 /* HALF_FLOAT_OES */) {
        ngl_logf_once("texfloat", "[NGL] float/half-float texture upload rejected (not implemented)");
        seterr(C, GL_INVALID_ENUM); return;
    }
    if (!client_bpp(fmt, type)) { seterr(C, GL_INVALID_ENUM); return; }
    /* APPLE_texture_format_BGRA8888: internalformat RGBA with format BGRA; Apple's
     * GLES2 rejects internalformat BGRA_EXT with INVALID_ENUM (measured). */
    if ((unsigned)ifmt == GL_BGRA_EXT) { seterr(C, GL_INVALID_ENUM); return; }
    int ifmt_ok = ((unsigned)ifmt == fmt) || ((unsigned)ifmt == GL_RGBA && fmt == GL_BGRA_EXT);
    if (!ifmt_ok) { seterr(C, GL_INVALID_OPERATION); return; }
    if (level < 0 || level >= MAX_LEVELS || w < 0 || h < 0 || w > 4096 || h > 4096 || border != 0 || (w >> level) > 4096) { seterr(C, GL_INVALID_VALUE); return; }
    if (bt == GL_TEXTURE_CUBE_MAP && w != h) { seterr(C, GL_INVALID_VALUE); return; }
    tex *t = bound_tex(C, bt);
    if (!t) { seterr(C, GL_INVALID_OPERATION); ngl_logf_once("tex0", "[NGL] glTexImage2D on texture name 0 (default texture objects are not implemented)"); return; }
    /* F-017: a NULL-pixel texture (render target) is calloc'ed so its pages
     * stay uncommitted until something is drawn into them. */
    uint8_t *img = pixels ? (uint8_t *)malloc((size_t)w * h * 4 + 4) : (uint8_t *)calloc((size_t)w * h * 4 + 4, 1);
    if (!img) { seterr(C, GL_OUT_OF_MEMORY); return; }
    {   /* F-017: trace large uploads (first 200) */
        static int ntr;
        if ((long)w * h >= 8192 && ntr++ < 200) {
            static const char *const lab[] = { "w=", "h=", "lvl=", "fmt=", "type=", "pix=", "heapKB=", "texlive=", "texdel=", "name=" };
            long v[] = { w, h, level, (long)fmt, (long)type, pixels ? 1 : 0, (long)(g_heap >> 10), g_tex_live, g_tex_deleted, (long)C->bound_tex[C->active_unit][bt == GL_TEXTURE_CUBE_MAP] };
            ngl_log_nums("texupload", v, lab, 10);
        }
    }
    if (pixels) copy_in(C, img, w * 4, w, h, fmt, type, pixels);
    free(t->img[face][level]);
    t->img[face][level] = img; t->w[face][level] = w; t->h[face][level] = h;
    tex_touch(t);
    if (level == 0) t->ifmt = (unsigned)ifmt == GL_BGRA_EXT ? GL_BGRA_EXT : (unsigned)ifmt;
}
void ngl_glTexSubImage2D(unsigned target, int level, int xo, int yo, int w, int h, unsigned fmt, unsigned type, const void *pixels) {
    CTXV
    unsigned bt; int face;
    if (!tex_target_face(target, &bt, &face)) { seterr(C, GL_INVALID_ENUM); return; }
    if (!client_bpp(fmt, type)) { seterr(C, GL_INVALID_ENUM); return; }
    tex *t = bound_tex(C, bt);
    if (!t || level < 0 || level >= MAX_LEVELS || !t->img[face][level]) { seterr(C, t ? GL_INVALID_OPERATION : GL_INVALID_OPERATION); return; }
    int W = t->w[face][level], H = t->h[face][level];
    if (xo < 0 || yo < 0 || w < 0 || h < 0 || xo + w > W || yo + h > H) { seterr(C, GL_INVALID_VALUE); return; }
    if (!pixels || !w || !h) return;
    copy_in(C, t->img[face][level] + ((long)yo * W + xo) * 4, W * 4, w, h, fmt, type, pixels);
    tex_touch(t);
}
void ngl_glCompressedTexImage2D(unsigned target, int level, unsigned ifmt, int w, int h, int border, int sz, const void *d) {
    CTXV (void)target; (void)level; (void)ifmt; (void)w; (void)h; (void)border; (void)sz; (void)d;
    ngl_logf_once("ctex", "[NGL] glCompressedTexImage2D: no compressed formats are supported (INVALID_ENUM)");
    seterr(C, GL_INVALID_ENUM);
}
void ngl_glCompressedTexSubImage2D(unsigned target, int level, int x, int y, int w, int h, unsigned f, int sz, const void *d) {
    CTXV (void)target; (void)level; (void)x; (void)y; (void)w; (void)h; (void)f; (void)sz; (void)d;
    seterr(C, GL_INVALID_ENUM);
}
static void tex_param(ngl_ctx *C, unsigned target, unsigned pname, int v) {
    if (target != GL_TEXTURE_2D && target != GL_TEXTURE_CUBE_MAP) { seterr(C, GL_INVALID_ENUM); return; }
    tex *t = bound_tex(C, target);
    if (!t) { seterr(C, GL_INVALID_OPERATION); return; }
    unsigned u = (unsigned)v;
    switch (pname) {
    case GL_TEXTURE_MIN_FILTER:
        if (u != GL_NEAREST && u != GL_LINEAR && (u < GL_NEAREST_MIPMAP_NEAREST || u > GL_LINEAR_MIPMAP_LINEAR)) { seterr(C, GL_INVALID_ENUM); return; }
        t->min_f = u; return;
    case GL_TEXTURE_MAG_FILTER:
        if (u != GL_NEAREST && u != GL_LINEAR) { seterr(C, GL_INVALID_ENUM); return; }
        t->mag_f = u; return;
    case GL_TEXTURE_WRAP_S: case GL_TEXTURE_WRAP_T:
        if (u != GL_REPEAT && u != GL_CLAMP_TO_EDGE && u != GL_MIRRORED_REPEAT) { seterr(C, GL_INVALID_ENUM); return; }
        if (pname == GL_TEXTURE_WRAP_S) t->wrap_s = u; else t->wrap_t = u;
        return;
    case GL_TEXTURE_MAX_LEVEL_APPLE: case GL_TEXTURE_MAX_ANISOTROPY_EXT:
        ngl_logf_once("texparam-ext", "[NGL] texture parameter MAX_LEVEL/ANISOTROPY accepted but has no effect");
        return;
    }
    seterr(C, GL_INVALID_ENUM);
}
void ngl_glTexParameteri(unsigned t, unsigned p, int v) { CTXV tex_param(C, t, p, v); }
void ngl_glTexParameterf(unsigned t, unsigned p, float v) { CTXV tex_param(C, t, p, (int)v); }
void ngl_glTexParameteriv(unsigned t, unsigned p, const int *v) { CTXV tex_param(C, t, p, v[0]); }
void ngl_glTexParameterfv(unsigned t, unsigned p, const float *v) { CTXV tex_param(C, t, p, (int)v[0]); }
void ngl_glGetTexParameteriv(unsigned target, unsigned pname, int *p) {
    CTXV tex *t = (target == GL_TEXTURE_2D || target == GL_TEXTURE_CUBE_MAP) ? bound_tex(C, target) : NULL;
    if (!t) { seterr(C, GL_INVALID_ENUM); return; }
    switch (pname) {
    case GL_TEXTURE_MIN_FILTER: *p = (int)t->min_f; return; case GL_TEXTURE_MAG_FILTER: *p = (int)t->mag_f; return;
    case GL_TEXTURE_WRAP_S: *p = (int)t->wrap_s; return; case GL_TEXTURE_WRAP_T: *p = (int)t->wrap_t; return;
    }
    seterr(C, GL_INVALID_ENUM);
}
void ngl_glGetTexParameterfv(unsigned target, unsigned pname, float *p) { int v = 0; ngl_glGetTexParameteriv(target, pname, &v); *p = (float)v; }
void ngl_glGenerateMipmap(unsigned target) {
    CTXV
    if (target != GL_TEXTURE_2D && target != GL_TEXTURE_CUBE_MAP) { seterr(C, GL_INVALID_ENUM); return; }
    tex *t = bound_tex(C, target);
    int faces = target == GL_TEXTURE_CUBE_MAP ? 6 : 1;
    if (!t || !t->img[0][0]) { seterr(C, GL_INVALID_OPERATION); return; }
    if (!is_pot(t->w[0][0]) || !is_pot(t->h[0][0])) { seterr(C, GL_INVALID_OPERATION); return; }
    for (int f = 0; f < faces; f++) {
        if (!t->img[f][0]) { seterr(C, GL_INVALID_OPERATION); return; }
        for (int l = 1; l < MAX_LEVELS; l++) {
            int pw = t->w[f][l - 1], ph = t->h[f][l - 1];
            if (pw == 1 && ph == 1) break;
            int w = pw > 1 ? pw / 2 : 1, h = ph > 1 ? ph / 2 : 1;
            uint8_t *img = (uint8_t *)malloc((size_t)w * h * 4);
            if (!img) { seterr(C, GL_OUT_OF_MEMORY); return; }
            const uint8_t *s = t->img[f][l - 1];
            for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) for (int k = 0; k < 4; k++) {
                int x0 = x * 2, y0 = y * 2, x1 = pw > 1 ? x0 + 1 : x0, y1 = ph > 1 ? y0 + 1 : y0;
                int sum = s[(y0 * pw + x0) * 4 + k] + s[(y0 * pw + x1) * 4 + k] + s[(y1 * pw + x0) * 4 + k] + s[(y1 * pw + x1) * 4 + k];
                img[(y * w + x) * 4 + k] = (uint8_t)((sum + 2) / 4);
            }
            free(t->img[f][l]);
            t->img[f][l] = img; t->w[f][l] = w; t->h[f][l] = h;
            tex_touch(t);
        }
    }
}

/* texture completeness (ES 2.0 §3.7.10 + NPOT restrictions) */
static int mip_filter(unsigned f) { return f >= GL_NEAREST_MIPMAP_NEAREST && f <= GL_LINEAR_MIPMAP_LINEAR; }
static int tex_complete(const tex *t) {
    if (!t || !t->img[0][0]) return 0;
    int faces = t->target == GL_TEXTURE_CUBE_MAP ? 6 : 1;
    int w0 = t->w[0][0], h0 = t->h[0][0];
    for (int f = 0; f < faces; f++) if (!t->img[f][0] || t->w[f][0] != w0 || t->h[f][0] != h0) return 0;
    int npot = !is_pot(w0) || !is_pot(h0);
    if (npot && (t->wrap_s != GL_CLAMP_TO_EDGE || t->wrap_t != GL_CLAMP_TO_EDGE || mip_filter(t->min_f))) return 0;
    if (mip_filter(t->min_f)) {
        for (int f = 0; f < faces; f++) {
            int w = w0, h = h0;
            for (int l = 0; l < MAX_LEVELS; l++) {
                if (!t->img[f][l] || t->w[f][l] != w || t->h[f][l] != h) return 0;
                if (w == 1 && h == 1) break;
                w = w > 1 ? w / 2 : 1; h = h > 1 ? h / 2 : 1;
            }
        }
    }
    return 1;
}

/* --------------------------------------------------------- renderbuffers */
static rbuf *rb_obj(ngl_ctx *C, unsigned n) { return (rbuf *)tget(&C->sh->rb, n); }
void ngl_glGenRenderbuffers(int n, unsigned *out) {
    CTXV if (n < 0) { seterr(C, GL_INVALID_VALUE); return; }
    for (int i = 0; i < n; i++) {
        unsigned nm = 1;
        while ((nm < C->sh->rb.n && C->sh->rb.p[nm]) || tget(&C->sh->gen_rb, nm)) nm++;
        tset(&C->sh->gen_rb, nm, (void *)1);
        out[i] = nm;
    }
}
void ngl_glBindRenderbuffer(unsigned target, unsigned n) {
    CTXV if (target != GL_RENDERBUFFER) { seterr(C, GL_INVALID_ENUM); return; }
    if (n && !rb_obj(C, n)) {
        rbuf *r = (rbuf *)calloc(1, sizeof *r);
        if (!r || !tset(&C->sh->rb, n, r)) { free(r); seterr(C, GL_OUT_OF_MEMORY); return; }
        tset(&C->sh->gen_rb, n, NULL);
        r->ifmt = GL_RGBA4;
    }
    C->rbo = n;
}
unsigned ngl_bound_renderbuffer(ngl_ctx *C) { return C->rbo; }
static int rb_alloc(rbuf *r, unsigned ifmt, int w, int h, int drawable) {
    uint8_t *col = NULL, *st = NULL; float *dp = NULL; int hwmem = 0;
    size_t n = (size_t)w * (size_t)h;
    int color = ifmt == GL_RGBA4 || ifmt == GL_RGB5_A1 || ifmt == GL_RGB565 || ifmt == GL_RGB8_OES || ifmt == GL_RGBA8_OES || ifmt == GL_RGBA || ifmt == GL_BGRA_EXT;
    int depth = ifmt == GL_DEPTH_COMPONENT16 || ifmt == GL_DEPTH_COMPONENT24_OES || ifmt == GL_DEPTH24_STENCIL8_OES;
    int sten = ifmt == GL_STENCIL_INDEX8 || ifmt == GL_DEPTH24_STENCIL8_OES;
    if (!color && !depth && !sten) return -1;
    if (color && drawable && g_hw && g_hw->alloc && w > 0 && h > 0 && (col = (uint8_t *)g_hw->alloc(w, h))) hwmem = 1;
    if (color && !col && !(col = (uint8_t *)calloc(n ? n : 1, 4))) return 0;
    rb_free_color(r); free(r->depth); free(r->stencil);
    r->color = col; r->hwmem = hwmem; r->depth = dp; r->stencil = st; r->ifmt = ifmt; r->w = w; r->h = h;
    r->has_depth = depth; r->has_sten = sten; r->dpend = 1.f; r->spend = 0;
    return 1;
}
void ngl_glRenderbufferStorage(unsigned target, unsigned ifmt, int w, int h) {
    CTXV
    if (target != GL_RENDERBUFFER) { seterr(C, GL_INVALID_ENUM); return; }
    if (w < 0 || h < 0 || w > 4096 || h > 4096) { seterr(C, GL_INVALID_VALUE); return; }
    rbuf *r = rb_obj(C, C->rbo);
    if (!r) { seterr(C, GL_INVALID_OPERATION); return; }
    int rc = rb_alloc(r, ifmt, w, h, 0);
    if (rc < 0) seterr(C, GL_INVALID_ENUM); else if (rc == 0) seterr(C, GL_OUT_OF_MEMORY);
}
int ngl_rb_storage_drawable(ngl_ctx *C, int w, int h) {
    rbuf *r = rb_obj(C, C->rbo);
    if (!r || w <= 0 || h <= 0 || w > 4096 || h > 4096) return 0;
    return rb_alloc(r, GL_RGBA8_OES, w, h, 1) == 1;
}
const uint8_t *ngl_rb_pixels(ngl_ctx *C, unsigned n, int *w, int *h) {
    rbuf *r = rb_obj(C, n);
    if (!r || !r->color) return NULL;
    *w = r->w; *h = r->h;
    return r->color;
}
void ngl_glDeleteRenderbuffers(int n, const unsigned *names) {
    CTXV if (n < 0) { seterr(C, GL_INVALID_VALUE); return; }
    for (int i = 0; i < n; i++) {
        unsigned nm = names[i];
        tset(&C->sh->gen_rb, nm, NULL);
        rbuf *r = rb_obj(C, nm);
        if (!r) continue;
        if (C->rbo == nm) C->rbo = 0;
        fbo *f = (fbo *)tget(&C->sh->fb, C->fbo);
        if (f) for (int a = 0; a < 3; a++) if (f->a[a].type == GL_RENDERBUFFER && f->a[a].name == nm) memset(&f->a[a], 0, sizeof f->a[a]);
        free_rb(r); tset(&C->sh->rb, nm, NULL);
    }
}
unsigned char ngl_glIsRenderbuffer(unsigned n) { CTX(0) return rb_obj(C, n) != NULL; }
void ngl_glGetRenderbufferParameteriv(unsigned target, unsigned pname, int *p) {
    CTXV if (target != GL_RENDERBUFFER) { seterr(C, GL_INVALID_ENUM); return; }
    rbuf *r = rb_obj(C, C->rbo);
    if (!r) { seterr(C, GL_INVALID_OPERATION); return; }
    int col = r->color != NULL;
    switch (pname) {
    case GL_RENDERBUFFER_WIDTH: *p = r->w; return; case GL_RENDERBUFFER_HEIGHT: *p = r->h; return;
    case GL_RENDERBUFFER_INTERNAL_FORMAT: *p = (int)r->ifmt; return;
    case GL_RENDERBUFFER_RED_SIZE: case GL_RENDERBUFFER_GREEN_SIZE: case GL_RENDERBUFFER_BLUE_SIZE: case GL_RENDERBUFFER_ALPHA_SIZE: *p = col ? 8 : 0; return;
    case GL_RENDERBUFFER_DEPTH_SIZE: *p = r->has_depth ? 24 : 0; return;
    case GL_RENDERBUFFER_STENCIL_SIZE: *p = r->has_sten ? 8 : 0; return;
    }
    seterr(C, GL_INVALID_ENUM);
}

/* ---------------------------------------------------------- framebuffers */
static fbo *fb_obj(ngl_ctx *C, unsigned n) { return (fbo *)tget(&C->sh->fb, n); }
void ngl_glGenFramebuffers(int n, unsigned *out) {
    CTXV if (n < 0) { seterr(C, GL_INVALID_VALUE); return; }
    for (int i = 0; i < n; i++) {
        unsigned nm = 1;
        while ((nm < C->sh->fb.n && C->sh->fb.p[nm]) || tget(&C->sh->gen_fb, nm)) nm++;
        tset(&C->sh->gen_fb, nm, (void *)1);
        out[i] = nm;
    }
}
void ngl_glBindFramebuffer(unsigned target, unsigned n) {
    CTXV if (target != GL_FRAMEBUFFER) { seterr(C, GL_INVALID_ENUM); return; }
    if (n && !fb_obj(C, n)) {
        fbo *f = (fbo *)calloc(1, sizeof *f);
        if (!f || !tset(&C->sh->fb, n, f)) { free(f); seterr(C, GL_OUT_OF_MEMORY); return; }
        tset(&C->sh->gen_fb, n, NULL);
    }
    C->fbo = n;
}
void ngl_glDeleteFramebuffers(int n, const unsigned *names) {
    CTXV if (n < 0) { seterr(C, GL_INVALID_VALUE); return; }
    for (int i = 0; i < n; i++) {
        tset(&C->sh->gen_fb, names[i], NULL);
        fbo *f = fb_obj(C, names[i]);
        if (!f) continue;
        if (C->fbo == names[i]) C->fbo = 0;
        free(f); tset(&C->sh->fb, names[i], NULL);
    }
}
unsigned char ngl_glIsFramebuffer(unsigned n) { CTX(0) return fb_obj(C, n) != NULL; }
static int att_index(unsigned a) { return a == GL_COLOR_ATTACHMENT0 ? 0 : a == GL_DEPTH_ATTACHMENT ? 1 : a == GL_STENCIL_ATTACHMENT ? 2 : -1; }
void ngl_glFramebufferRenderbuffer(unsigned target, unsigned att, unsigned rbt, unsigned rb) {
    CTXV
    int ai = att_index(att);
    if (target != GL_FRAMEBUFFER || ai < 0 || (rbt != GL_RENDERBUFFER && rb)) { seterr(C, GL_INVALID_ENUM); return; }
    fbo *f = fb_obj(C, C->fbo);
    if (!f || (rb && !rb_obj(C, rb))) { seterr(C, GL_INVALID_OPERATION); return; }
    memset(&f->a[ai], 0, sizeof f->a[ai]);
    if (rb) { f->a[ai].type = GL_RENDERBUFFER; f->a[ai].name = rb; }
}
void ngl_glFramebufferTexture2D(unsigned target, unsigned att, unsigned textarget, unsigned t, int level) {
    CTXV
    int ai = att_index(att);
    unsigned bt; int face;
    if (target != GL_FRAMEBUFFER || ai < 0) { seterr(C, GL_INVALID_ENUM); return; }
    fbo *f = fb_obj(C, C->fbo);
    if (!f) { seterr(C, GL_INVALID_OPERATION); return; }
    memset(&f->a[ai], 0, sizeof f->a[ai]);
    if (!t) return;
    if (!tex_target_face(textarget, &bt, &face)) { seterr(C, GL_INVALID_ENUM); return; }
    tex *tx = tex_obj(C, t);
    if (!tx || (tx->target && tx->target != bt)) { seterr(C, GL_INVALID_OPERATION); return; }
    if (level != 0) { seterr(C, GL_INVALID_VALUE); return; }
    f->a[ai].type = GL_TEXTURE; f->a[ai].name = t; f->a[ai].level = level; f->a[ai].face = (unsigned)face;
}
void ngl_glGetFramebufferAttachmentParameteriv(unsigned target, unsigned att, unsigned pname, int *p) {
    CTXV int ai = att_index(att);
    if (target != GL_FRAMEBUFFER || ai < 0) { seterr(C, GL_INVALID_ENUM); return; }
    fbo *f = fb_obj(C, C->fbo);
    if (!f) { seterr(C, GL_INVALID_OPERATION); return; }
    attach *a = &f->a[ai];
    switch (pname) {
    case GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE: *p = (int)a->type; return;
    case GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME: if (!a->type) break; *p = (int)a->name; return;
    case GL_FRAMEBUFFER_ATTACHMENT_TEXTURE_LEVEL: if (a->type != GL_TEXTURE) break; *p = a->level; return;
    case GL_FRAMEBUFFER_ATTACHMENT_TEXTURE_CUBE_MAP_FACE: {
        if (a->type != GL_TEXTURE) break;
        tex *t = tex_obj(C, a->name);
        *p = (t && t->target == GL_TEXTURE_CUBE_MAP) ? (int)(GL_TEXTURE_CUBE_MAP_POSITIVE_X + a->face) : 0;
        return;
    }
    }
    seterr(C, GL_INVALID_ENUM);
}

/* resolved render target */
typedef struct rtarget {
    uint8_t *color; int cw, ch;
    float *depth; uint8_t *stencil; int dw, dh;
    int w, h;
    rbuf *drb, *srb;    /* lazy depth/stencil owners (see rbuf) */
} rtarget;
/* Give the target real depth/stencil memory, filled with the recorded uniform value.
 * Returns 0 on allocation failure (caller reports GL_OUT_OF_MEMORY). */
static int materialize(rtarget *T, int need_depth, int need_sten) {
    size_t n = (size_t)T->w * (size_t)T->h;
    if (need_depth && T->drb && !T->drb->depth) {
        float *d = (float *)malloc(sizeof(float) * (n ? n : 1)); if (!d) return 0;
        for (size_t i = 0; i < n; i++) d[i] = T->drb->dpend;
        T->drb->depth = d;
    }
    if (need_sten && T->srb && !T->srb->stencil) {
        uint8_t *st = (uint8_t *)malloc(n ? n : 1); if (!st) return 0;
        memset(st, T->srb->spend, n ? n : 1);
        T->srb->stencil = st;
    }
    if (T->drb) T->depth = T->drb->depth;
    if (T->srb) T->stencil = T->srb->stencil;
    return 1;
}
static unsigned resolve_fb(ngl_ctx *C, rtarget *T) {
    memset(T, 0, sizeof *T);
    if (!C->fbo) {
        ngl_logf_once("fb0", "[NGL] draw/clear/read on framebuffer 0: EAGL has no default framebuffer");
        return GL_FRAMEBUFFER_UNSUPPORTED;
    }
    fbo *f = fb_obj(C, C->fbo);
    if (!f) return GL_FRAMEBUFFER_UNSUPPORTED;
    int any = 0, w = -1, h = -1;
    for (int ai = 0; ai < 3; ai++) {
        attach *a = &f->a[ai];
        if (!a->type) continue;
        int aw, ah;
        if (a->type == GL_RENDERBUFFER) {
            rbuf *r = rb_obj(C, a->name);
            if (!r || !r->w || !r->h) return GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT;
            aw = r->w; ah = r->h;
            if (ai == 0) { if (!r->color) return GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT; T->color = r->color; T->cw = aw; T->ch = ah; }
            if (ai == 1) { if (!r->has_depth) return GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT; T->depth = r->depth; T->drb = r; }
            if (ai == 2) { if (!r->has_sten) return GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT; T->stencil = r->stencil; T->srb = r; }
        } else {
            tex *t = tex_obj(C, a->name);
            if (ai != 0 || !t || !t->img[a->face][a->level]) return GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT;
            unsigned fmt = t->ifmt;
            if (fmt != GL_RGBA && fmt != GL_RGB && fmt != GL_BGRA_EXT) return GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT;
            aw = t->w[a->face][a->level]; ah = t->h[a->face][a->level];
            T->color = t->img[a->face][a->level]; T->cw = aw; T->ch = ah;
            tex_touch(t);   /* the caller may draw or clear into it */
        }
        if (w >= 0 && (aw != w || ah != h)) return GL_FRAMEBUFFER_INCOMPLETE_DIMENSIONS;
        w = aw; h = ah; any = 1;
    }
    if (!any) return GL_FRAMEBUFFER_INCOMPLETE_MISSING_ATTACHMENT;
    T->w = w; T->h = h; T->dw = w; T->dh = h;
    return GL_FRAMEBUFFER_COMPLETE;
}
unsigned ngl_glCheckFramebufferStatus(unsigned target) {
    CTX(0) if (target != GL_FRAMEBUFFER) { seterr(C, GL_INVALID_ENUM); return 0; }
    rtarget T;
    return resolve_fb(C, &T);
}

/* ------------------------------------------------------------------ clear */
static void intersect(int *x0, int *y0, int *x1, int *y1, int ax, int ay, int aw, int ah) {
    if (*x0 < ax) *x0 = ax; if (*y0 < ay) *y0 = ay;
    if (*x1 > ax + aw) *x1 = ax + aw; if (*y1 > ay + ah) *y1 = ay + ah;
}
static uint8_t f2u8(float f) { f = f < 0 ? 0 : f > 1 ? 1 : f; return (uint8_t)(f * 255.f + 0.5f); }
void ngl_glClear(unsigned mask) {
    CTXV
    if (mask & ~(unsigned)(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT)) { seterr(C, GL_INVALID_VALUE); return; }
    rtarget T;
    if (resolve_fb(C, &T) != GL_FRAMEBUFFER_COMPLETE) { seterr(C, GL_INVALID_FRAMEBUFFER_OPERATION); return; }
    int x0 = 0, y0 = 0, x1 = T.w, y1 = T.h;
    if (C->en_scissor) intersect(&x0, &y0, &x1, &y1, C->sc[0], C->sc[1], C->sc[2], C->sc[3]);
    if (x0 >= x1 || y0 >= y1) return;
    if ((mask & GL_COLOR_BUFFER_BIT) && T.color) {
        C->st.clear_px += (unsigned long long)(x1 - x0) * (unsigned long long)(y1 - y0);
        uint8_t v[4]; for (int k = 0; k < 4; k++) v[k] = f2u8(C->clear_c[k]);
        int all = C->cmask[0] && C->cmask[1] && C->cmask[2] && C->cmask[3];
        uint32_t px = (uint32_t)v[0] | (uint32_t)v[1] << 8 | (uint32_t)v[2] << 16 | (uint32_t)v[3] << 24;
        if (all && g_hw && g_hw->fill && T.cw == T.w && T.ch == T.h && g_hw->fill(T.color, T.cw, T.ch, x0, y0, x1, y1, px)) C->st.hw_clear_px += (unsigned long long)(x1 - x0) * (unsigned long long)(y1 - y0);
        else if (all && !ngl_clearfast_disable && (((uintptr_t)T.color & 3u) == 0u)) {
            /* Fast path: full colour mask and 4-byte aligned target.  One 32-bit
             * store per pixel (same little-endian RGBA value as the byte loop). */
            uint8_t *row = T.color + ((long)y0 * T.w + x0) * 4;
            for (int y = y0; y < y1; y++) {
                uint32_t *q = (uint32_t *)row;
                int n = x1 - x0;
                while (n >= 4) { q[0] = q[1] = q[2] = q[3] = px; q += 4; n -= 4; }
                while (n-- > 0) *q++ = px;
                row += (long)T.w * 4;
            }
        } else for (int y = y0; y < y1; y++) {
            uint8_t *p = T.color + ((long)y * T.w + x0) * 4;
            for (int x = x0; x < x1; x++, p += 4) for (int k = 0; k < 4; k++) if (C->cmask[k]) p[k] = v[k];
        }
    }
    int full = x0 == 0 && y0 == 0 && x1 == T.w && y1 == T.h;
    if ((mask & GL_DEPTH_BUFFER_BIT) && T.drb && !T.depth && C->depth_mask) {
        if (full) { T.drb->dpend = C->clear_d; mask &= ~(unsigned)GL_DEPTH_BUFFER_BIT; }
        else if (!materialize(&T, 1, 0)) { seterr(C, GL_OUT_OF_MEMORY); return; }
    }
    if ((mask & GL_STENCIL_BUFFER_BIT) && T.srb && !T.stencil) {
        if (full && (uint8_t)C->st_wmask[0] == 0xff) { T.srb->spend = (uint8_t)C->clear_s; mask &= ~(unsigned)GL_STENCIL_BUFFER_BIT; }
        else if (!materialize(&T, 0, 1)) { seterr(C, GL_OUT_OF_MEMORY); return; }
    }
    if ((mask & GL_DEPTH_BUFFER_BIT) && T.depth && C->depth_mask)
        for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) T.depth[(long)y * T.w + x] = C->clear_d;
    if ((mask & GL_STENCIL_BUFFER_BIT) && T.stencil) {
        uint8_t wm = (uint8_t)C->st_wmask[0], v = (uint8_t)C->clear_s;
        for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) { uint8_t *s = &T.stencil[(long)y * T.w + x]; *s = (uint8_t)((*s & ~wm) | (v & wm)); }
    }
}

/* ------------------------------------------------------------- readback */
void ngl_glReadPixels(int x, int y, int w, int h, unsigned fmt, unsigned type, void *pixels) {
    CTXV
    if (w < 0 || h < 0) { seterr(C, GL_INVALID_VALUE); return; }
    if (!((fmt == GL_RGBA || fmt == GL_BGRA_EXT) && type == GL_UNSIGNED_BYTE)) { seterr(C, GL_INVALID_OPERATION); return; }
    rtarget T;
    if (resolve_fb(C, &T) != GL_FRAMEBUFFER_COMPLETE) { seterr(C, GL_INVALID_FRAMEBUFFER_OPERATION); return; }
    if (!T.color) { seterr(C, GL_INVALID_OPERATION); return; }
    long stride = ((long)w * 4 + C->pack_align - 1) / C->pack_align * C->pack_align;
    uint8_t *out = (uint8_t *)pixels;
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
        int sx = x + i, sy = y + j;
        if (sx < 0 || sy < 0 || sx >= T.w || sy >= T.h) continue;   /* undefined: leave untouched */
        const uint8_t *s = T.color + ((long)sy * T.w + sx) * 4;
        uint8_t *d = out + j * stride + i * 4;
        if (fmt == GL_RGBA) { d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; d[3] = s[3]; }
        else { d[0] = s[2]; d[1] = s[1]; d[2] = s[0]; d[3] = s[3]; }
    }
}
void ngl_glCopyTexImage2D(unsigned target, int level, unsigned ifmt, int x, int y, int w, int h, int border) {
    CTXV
    rtarget T;
    if (resolve_fb(C, &T) != GL_FRAMEBUFFER_COMPLETE || !T.color) { seterr(C, GL_INVALID_FRAMEBUFFER_OPERATION); return; }
    if (ifmt != GL_RGBA && ifmt != GL_RGB && ifmt != GL_LUMINANCE && ifmt != GL_ALPHA && ifmt != GL_LUMINANCE_ALPHA) { seterr(C, GL_INVALID_ENUM); return; }
    uint8_t *tmp = (uint8_t *)malloc((size_t)(w > 0 ? w : 1) * (h > 0 ? h : 1) * 4);
    if (!tmp) { seterr(C, GL_OUT_OF_MEMORY); return; }
    memset(tmp, 0, (size_t)(w > 0 ? w : 1) * (h > 0 ? h : 1) * 4);
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
        int sx = x + i, sy = y + j;
        if (sx >= 0 && sy >= 0 && sx < T.w && sy < T.h) memcpy(tmp + ((long)j * w + i) * 4, T.color + ((long)sy * T.w + sx) * 4, 4);
    }
    int save = C->unpack_align; C->unpack_align = 4;
    ngl_glTexImage2D(target, level, GL_RGBA, w, h, border, GL_RGBA, GL_UNSIGNED_BYTE, tmp);
    C->unpack_align = save;
    unsigned bt; int face;
    if (tex_target_face(target, &bt, &face)) { tex *t = bound_tex(C, bt); if (t && level == 0) t->ifmt = ifmt; }
    free(tmp);
}
void ngl_glCopyTexSubImage2D(unsigned target, int level, int xo, int yo, int x, int y, int w, int h) {
    CTXV
    rtarget T;
    if (resolve_fb(C, &T) != GL_FRAMEBUFFER_COMPLETE || !T.color) { seterr(C, GL_INVALID_FRAMEBUFFER_OPERATION); return; }
    unsigned bt; int face;
    if (!tex_target_face(target, &bt, &face)) { seterr(C, GL_INVALID_ENUM); return; }
    tex *t = bound_tex(C, bt);
    if (!t || level < 0 || level >= MAX_LEVELS || !t->img[face][level]) { seterr(C, GL_INVALID_OPERATION); return; }
    int W = t->w[face][level], H = t->h[face][level];
    if (xo < 0 || yo < 0 || xo + w > W || yo + h > H || w < 0 || h < 0) { seterr(C, GL_INVALID_VALUE); return; }
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
        int sx = x + i, sy = y + j;
        if (sx >= 0 && sy >= 0 && sx < T.w && sy < T.h) memcpy(t->img[face][level] + ((long)(yo + j) * W + xo + i) * 4, T.color + ((long)sy * T.w + sx) * 4, 4);
    }
    tex_touch(t);
}

/* --------------------------------------------------------------- shaders */
static unsigned sp_new(ngl_ctx *C, void *obj, int kind) {
    unsigned nm = 1;
    while (nm < C->sh->sp.n && C->sh->sp.p[nm]) nm++;
    if (!tset(&C->sh->sp, nm, obj)) return 0;
    sp_set_kind(C->sh, nm, kind);
    return nm;
}
unsigned ngl_glCreateShader(unsigned type) {
    CTX(0)
    if (type != GL_VERTEX_SHADER && type != GL_FRAGMENT_SHADER) { seterr(C, GL_INVALID_ENUM); return 0; }
    shd *s = (shd *)calloc(1, sizeof *s);
    if (!s) { seterr(C, GL_OUT_OF_MEMORY); return 0; }
    s->type = type;
    unsigned n = sp_new(C, s, 1);
    if (!n) { free(s); seterr(C, GL_OUT_OF_MEMORY); }
    return n;
}
void ngl_glShaderSource(unsigned sh, int count, const char *const *str, const int *len) {
    CTXV
    if (count < 0) { seterr(C, GL_INVALID_VALUE); return; }
    shd *s = get_shader(C, sh);
    if (!s) { seterr(C, get_program(C, sh) ? GL_INVALID_OPERATION : GL_INVALID_VALUE); return; }
    size_t total = 0;
    for (int i = 0; i < count; i++) total += (len && len[i] >= 0) ? (size_t)len[i] : (str[i] ? strlen(str[i]) : 0);
    char *src = (char *)malloc(total + 1);
    if (!src) { seterr(C, GL_OUT_OF_MEMORY); return; }
    size_t o = 0;
    for (int i = 0; i < count; i++) {
        size_t l = (len && len[i] >= 0) ? (size_t)len[i] : (str[i] ? strlen(str[i]) : 0);
        if (l) memcpy(src + o, str[i], l);
        o += l;
    }
    src[o] = 0;
    free(s->src); s->src = src;
}
void ngl_glCompileShader(unsigned sh) {
    CTXV
    shd *s = get_shader(C, sh);
    if (!s) { seterr(C, get_program(C, sh) ? GL_INVALID_OPERATION : GL_INVALID_VALUE); return; }
    unsigned t0 = pf_now();
    ngsl_shader *cs = ngsl_compile(s->type == GL_VERTEX_SHADER ? NGSL_VERTEX : NGSL_FRAGMENT, s->src ? s->src : "");
    g_pf.compile_us += pf_us(t0); g_pf.compiles++; g_pf.src_bytes += s->src ? (unsigned)strlen(s->src) : 0;
    C->st.compiles++;
    cs_release(s->cs); s->cs = NULL;
    free(s->log); s->log = NULL;
    if (!cs) { seterr(C, GL_OUT_OF_MEMORY); return; }
    s->log = (char *)malloc(strlen(cs->log) + 1);
    if (s->log) strcpy(s->log, cs->log);
    if (!cs->ok) C->st.compile_fail++;
    s->cs = (cshader *)calloc(1, sizeof(cshader));
    if (!s->cs) { ngsl_free(cs); seterr(C, GL_OUT_OF_MEMORY); return; }
    s->cs->s = cs; s->cs->refs = 1;
    g_pf.shaders_live++; g_pf.shader_bytes_live += sh_bytes(cs);
    if (g_pf.shader_bytes_live > g_pf.shader_bytes_peak) g_pf.shader_bytes_peak = g_pf.shader_bytes_live;
}
void ngl_glShaderBinary(int n, const unsigned *sh, unsigned fmt, const void *b, int len) {
    CTXV (void)n; (void)sh; (void)fmt; (void)b; (void)len; seterr(C, GL_INVALID_ENUM);
}
static void maybe_free_shader(ngl_ctx *C, unsigned n) {
    shd *s = get_shader(C, n);
    if (s && s->delete_pending && s->attach_count == 0) { free_shd(s); tset(&C->sh->sp, n, NULL); sp_set_kind(C->sh, n, 0); }
}
void ngl_glDeleteShader(unsigned n) {
    CTXV if (!n) return;
    shd *s = get_shader(C, n);
    if (!s) { seterr(C, get_program(C, n) ? GL_INVALID_OPERATION : GL_INVALID_VALUE); return; }
    s->delete_pending = 1;
    maybe_free_shader(C, n);
}
unsigned char ngl_glIsShader(unsigned n) { CTX(0) return get_shader(C, n) != NULL; }
void ngl_glGetShaderiv(unsigned n, unsigned pname, int *p) {
    CTXV shd *s = get_shader(C, n);
    if (!s) { seterr(C, get_program(C, n) ? GL_INVALID_OPERATION : GL_INVALID_VALUE); return; }
    switch (pname) {
    case GL_SHADER_TYPE: *p = (int)s->type; return;
    case GL_DELETE_STATUS: *p = s->delete_pending; return;
    case GL_COMPILE_STATUS: *p = s->cs && s->cs->s->ok; return;
    case GL_INFO_LOG_LENGTH: *p = s->log && s->log[0] ? (int)strlen(s->log) + 1 : 0; return;
    case GL_SHADER_SOURCE_LENGTH: *p = s->src ? (int)strlen(s->src) + 1 : 0; return;
    }
    seterr(C, GL_INVALID_ENUM);
}
static void copy_str(const char *src, int bufsize, int *length, char *dst) {
    if (bufsize <= 0 || !dst) { if (length) *length = 0; return; }
    int n = src ? (int)strlen(src) : 0;
    if (n > bufsize - 1) n = bufsize - 1;
    if (n) memcpy(dst, src, (size_t)n);
    dst[n] = 0;
    if (length) *length = n;
}
void ngl_glGetShaderInfoLog(unsigned n, int bs, int *len, char *log) {
    CTXV shd *s = get_shader(C, n);
    if (!s) { seterr(C, get_program(C, n) ? GL_INVALID_OPERATION : GL_INVALID_VALUE); return; }
    if (bs < 0) { seterr(C, GL_INVALID_VALUE); return; }
    copy_str(s->log, bs, len, log);
}
void ngl_glGetShaderSource(unsigned n, int bs, int *len, char *src) {
    CTXV shd *s = get_shader(C, n);
    if (!s) { seterr(C, get_program(C, n) ? GL_INVALID_OPERATION : GL_INVALID_VALUE); return; }
    copy_str(s->src, bs, len, src);
}
void ngl_glGetShaderPrecisionFormat(unsigned st, unsigned pt, int *range, int *prec) {
    CTXV
    if ((st != GL_VERTEX_SHADER && st != GL_FRAGMENT_SHADER) || pt < GL_LOW_FLOAT || pt > GL_HIGH_INT) { seterr(C, GL_INVALID_ENUM); return; }
    if (pt <= GL_LOW_FLOAT + 2) { range[0] = 127; range[1] = 127; *prec = 23; }   /* binary32 for every float precision */
    else { range[0] = 24; range[1] = 24; *prec = 0; }                              /* ints held exactly in binary32 */
}

/* -------------------------------------------------------------- programs */
unsigned ngl_glCreateProgram(void) {
    CTX(0)
    prg *p = (prg *)calloc(1, sizeof *p);
    if (!p) { seterr(C, GL_OUT_OF_MEMORY); return 0; }
    unsigned n = sp_new(C, p, 2);
    if (!n) { free(p); seterr(C, GL_OUT_OF_MEMORY); }
    return n;
}
void ngl_glAttachShader(unsigned pn, unsigned sn) {
    CTXV prg *p = get_program(C, pn); shd *s = get_shader(C, sn);
    if (!p) { seterr(C, get_shader(C, pn) ? GL_INVALID_OPERATION : GL_INVALID_VALUE); return; }
    if (!s) { seterr(C, get_program(C, sn) ? GL_INVALID_OPERATION : GL_INVALID_VALUE); return; }
    unsigned *slot = s->type == GL_VERTEX_SHADER ? &p->vs : &p->fs;
    if (*slot) { seterr(C, GL_INVALID_OPERATION); return; }
    *slot = sn; s->attach_count++;
}
void ngl_glDetachShader(unsigned pn, unsigned sn) {
    CTXV prg *p = get_program(C, pn); shd *s = get_shader(C, sn);
    if (!p) { seterr(C, get_shader(C, pn) ? GL_INVALID_OPERATION : GL_INVALID_VALUE); return; }
    if (!s) { seterr(C, get_program(C, sn) ? GL_INVALID_OPERATION : GL_INVALID_VALUE); return; }
    unsigned *slot = p->vs == sn ? &p->vs : p->fs == sn ? &p->fs : NULL;
    if (!slot) { seterr(C, GL_INVALID_OPERATION); return; }
    *slot = 0; s->attach_count--;
    maybe_free_shader(C, sn);
}
void ngl_glGetAttachedShaders(unsigned pn, int max, int *count, unsigned *out) {
    CTXV prg *p = get_program(C, pn);
    if (!p) { seterr(C, get_shader(C, pn) ? GL_INVALID_OPERATION : GL_INVALID_VALUE); return; }
    int n = 0;
    if (p->vs && n < max) out[n++] = p->vs;
    if (p->fs && n < max) out[n++] = p->fs;
    if (count) *count = n;
}
void ngl_glBindAttribLocation(unsigned pn, unsigned idx, const char *name) {
    CTXV prg *p = get_program(C, pn);
    if (!p) { seterr(C, get_shader(C, pn) ? GL_INVALID_OPERATION : GL_INVALID_VALUE); return; }
    if (idx >= MAX_ATTRIBS) { seterr(C, GL_INVALID_VALUE); return; }
    if (!strncmp(name, "gl_", 3)) { seterr(C, GL_INVALID_OPERATION); return; }
    for (int i = 0; i < p->nbind; i++) if (!strcmp(p->bind_names[i], name)) { p->bind_locs[i] = (int)idx; return; }
    if (p->nbind >= MAX_ATTRIBS * 2) return;
    strncpy(p->bind_names[p->nbind], name, 63); p->bind_names[p->nbind][63] = 0;
    p->bind_locs[p->nbind++] = (int)idx;
}
typedef struct pstr { char *p; int n, cap; } pstr;
static void ps_add(pstr *s, const char *a) {
    int l = (int)strlen(a);
    if (s->n + l + 1 > s->cap) { int nc = (s->n + l + 1) * 2; char *np = (char *)realloc(s->p, (size_t)nc); if (!np) return; s->p = np; s->cap = nc; }
    memcpy(s->p + s->n, a, (size_t)l); s->n += l; s->p[s->n] = 0;
}
static int bound_loc(prg *p, const char *name) {
    for (int i = 0; i < p->nbind; i++) if (!strcmp(p->bind_names[i], name)) return p->bind_locs[i];
    return -1;
}
void ngl_glLinkProgram(unsigned pn) {
    CTXV prg *p = get_program(C, pn);
    if (!p) { seterr(C, get_shader(C, pn) ? GL_INVALID_OPERATION : GL_INVALID_VALUE); return; }
    C->st.links++;
    pstr log = { 0 };
    ps_add(&log, "");
    shd *vs = get_shader(C, p->vs), *fs = get_shader(C, p->fs);
    int ok = 1;
    if (!vs || !fs) { ps_add(&log, "ERROR: Link failed because a vertex and a fragment shader must both be attached.\n"); ok = 0; }
    else if (!vs->cs || !vs->cs->s->ok || !fs->cs || !fs->cs->s->ok) { ps_add(&log, "ERROR: One or more attached shaders not successfully compiled\n"); ok = 0; }
    /* new link state, built aside and swapped in only on success */
    prg np; memset(&np, 0, sizeof np);
    if (ok) {
        ngsl_shader *V = vs->cs->s, *F = fs->cs->s;
        /* varyings */
        int nvary = 0;
        for (int i = 0; i < F->nvaryings && ok; i++) {
            const ngsl_var *fv = &F->varyings[i];
            const ngsl_var *vv = NULL;
            for (int j = 0; j < V->nvaryings; j++) if (!strcmp(V->varyings[j].name, fv->name)) vv = &V->varyings[j];
            if (!vv) {
                if (fv->used) { ps_add(&log, "ERROR: Input of fragment shader '"); ps_add(&log, fv->name); ps_add(&log, "' not written by vertex shader\n"); ok = 0; }
                continue;
            }
            if (vv->gltype != fv->gltype || vv->count != fv->count) { ps_add(&log, "ERROR: varying type mismatch '"); ps_add(&log, fv->name); ps_add(&log, "'\n"); ok = 0; continue; }
            np.vm[np.nvm].vs = vv->off; np.vm[np.nvm].fs = fv->off; np.vm[np.nvm].n = vv->esize * vv->count;
            nvary += np.vm[np.nvm].n;
            np.nvm++;
        }
        np.nvary = nvary;
        if (nvary > 8 * 4 + 4) { ps_add(&log, "ERROR: too many varyings\n"); ok = 0; }
        /* attributes: explicit bindings, layout locations, then lowest free */
        int used_loc[MAX_ATTRIBS] = { 0 };
        for (int pass = 0; pass < 2 && ok; pass++) {
            for (int i = 0; i < V->nattribs && ok; i++) {
                const ngsl_var *a = &V->attribs[i];
                if (!a->used) continue;
                int nloc = a->esize == 16 ? 4 : a->esize == 9 ? 3 : (a->gltype == 0x8B5A ? 2 : 1);
                int loc = bound_loc(p, a->name);
                if (loc < 0) loc = a->loc;
                if (pass == 0 && loc < 0) continue;
                if (pass == 1 && loc >= 0) continue;
                if (pass == 1) {
                    for (loc = 0; loc + nloc <= MAX_ATTRIBS; loc++) {
                        int freeok = 1;
                        for (int k = 0; k < nloc; k++) if (used_loc[loc + k]) freeok = 0;
                        if (freeok) break;
                    }
                }
                if (loc + nloc > MAX_ATTRIBS) { ps_add(&log, "ERROR: too many vertex attributes\n"); ok = 0; break; }
                for (int k = 0; k < nloc; k++) used_loc[loc + k] = 1;   /* aliasing is allowed by ES2; last wins */
                aent *e = &np.a[np.na++];
                strncpy(e->name, a->name, 63); e->gltype = a->gltype; e->loc = loc; e->vsoff = a->off; e->nloc = nloc; e->esize = a->esize;
            }
        }
        /* uniforms: union of both stages, matched by name */
        int cap = V->nuniforms + F->nuniforms;
        np.u = (uent *)calloc((size_t)(cap ? cap : 1), sizeof(uent));
        int nloc = 0, nvals = 0;
        for (int st = 0; st < 2 && ok && np.u; st++) {
            ngsl_shader *S = st ? F : V;
            for (int i = 0; i < S->nuniforms && ok; i++) {
                const ngsl_var *u = &S->uniforms[i];
                if (!u->used) continue;
                uent *e = NULL;
                for (int k = 0; k < np.nu; k++) if (!strcmp(np.u[k].name, u->name)) e = &np.u[k];
                if (e) {
                    if (e->gltype != u->gltype || e->count != u->count) { ps_add(&log, "ERROR: uniform type mismatch between stages '"); ps_add(&log, u->name); ps_add(&log, "'\n"); ok = 0; break; }
                    e->voff[st] = u->off;
                    continue;
                }
                e = &np.u[np.nu++];
                strncpy(e->name, u->name, 63);
                e->gltype = u->gltype; e->count = u->count; e->esize = u->esize;
                e->voff[0] = e->voff[1] = -1; e->voff[st] = u->off;
                e->loc = nloc; nloc += u->count;
                e->store = nvals; nvals += u->esize * u->count;
            }
        }
        if (ok && !np.u) { ok = 0; ps_add(&log, "ERROR: out of memory\n"); }
        if (ok) {
            np.uvals = (float *)calloc((size_t)(nvals ? nvals : 1), sizeof(float));
            np.locmap = (int *)calloc((size_t)(nloc ? nloc : 1), sizeof(int));
            np.nuvals = nvals; np.nlocs = nloc;
            if (!np.uvals || !np.locmap) { ok = 0; ps_add(&log, "ERROR: out of memory\n"); }
            else for (int k = 0; k < np.nu; k++) for (int e = 0; e < np.u[k].count; e++) np.locmap[np.u[k].loc + e] = k;
        }
        if (ok) { np.lvs = vs->cs; np.lfs = fs->cs; vs->cs->refs++; fs->cs->refs++; }
    }
    if (ok) {
        cs_release(p->lvs); cs_release(p->lfs); free(p->u); free(p->uvals); free(p->locmap);
        p->lvs = np.lvs; p->lfs = np.lfs; p->u = np.u; p->nu = np.nu; p->uvals = np.uvals; p->nuvals = np.nuvals;
        p->locmap = np.locmap; p->nlocs = np.nlocs;
        memcpy(p->a, np.a, sizeof np.a); p->na = np.na;
        memcpy(p->vm, np.vm, sizeof np.vm); p->nvm = np.nvm; p->nvary = np.nvary;
        p->linked = 1;
    } else {
        free(np.u); free(np.uvals); free(np.locmap);
        p->linked = 0;
        C->st.link_fail++;
    }
    free(p->log); p->log = log.p;
}
void ngl_glValidateProgram(unsigned pn) {
    CTXV prg *p = get_program(C, pn);
    if (!p) { seterr(C, get_shader(C, pn) ? GL_INVALID_OPERATION : GL_INVALID_VALUE); return; }
    p->validated = p->linked;
}
void ngl_glUseProgram(unsigned pn) {
    CTXV
    if (pn) {
        prg *p = get_program(C, pn);
        if (!p) { seterr(C, get_shader(C, pn) ? GL_INVALID_OPERATION : GL_INVALID_VALUE); return; }
        if (!p->linked) { seterr(C, GL_INVALID_OPERATION); return; }
    }
    unsigned old = C->program;
    C->program = pn;
    prg *op = get_program(C, old);
    if (op && op->delete_pending && old != pn) {
        shd *v = get_shader(C, op->vs), *f = get_shader(C, op->fs);
        if (v) v->attach_count--; if (f) f->attach_count--;
        unsigned vs = op->vs, fs = op->fs;
        free_prg(op); tset(&C->sh->sp, old, NULL); sp_set_kind(C->sh, old, 0);
        maybe_free_shader(C, vs); maybe_free_shader(C, fs);
    }
}
void ngl_glDeleteProgram(unsigned pn) {
    CTXV if (!pn) return;
    prg *p = get_program(C, pn);
    if (!p) { seterr(C, get_shader(C, pn) ? GL_INVALID_OPERATION : GL_INVALID_VALUE); return; }
    p->delete_pending = 1;
    if (C->program == pn) return;
    shd *v = get_shader(C, p->vs), *f = get_shader(C, p->fs);
    if (v) v->attach_count--; if (f) f->attach_count--;
    unsigned vs = p->vs, fs = p->fs;
    free_prg(p); tset(&C->sh->sp, pn, NULL); sp_set_kind(C->sh, pn, 0);
    maybe_free_shader(C, vs); maybe_free_shader(C, fs);
}
unsigned char ngl_glIsProgram(unsigned n) { CTX(0) return get_program(C, n) != NULL; }
void ngl_glGetProgramiv(unsigned pn, unsigned pname, int *v) {
    CTXV prg *p = get_program(C, pn);
    if (!p) { seterr(C, get_shader(C, pn) ? GL_INVALID_OPERATION : GL_INVALID_VALUE); return; }
    switch (pname) {
    case GL_DELETE_STATUS: *v = p->delete_pending; return;
    case GL_LINK_STATUS: *v = p->linked; return;
    case GL_VALIDATE_STATUS: *v = p->validated; return;
    case GL_INFO_LOG_LENGTH: *v = p->log && p->log[0] ? (int)strlen(p->log) + 1 : 0; return;
    case GL_ATTACHED_SHADERS: *v = (p->vs != 0) + (p->fs != 0); return;
    case GL_ACTIVE_ATTRIBUTES: *v = p->linked ? p->na : 0; return;
    case GL_ACTIVE_UNIFORMS: *v = p->linked ? p->nu : 0; return;
    case GL_ACTIVE_ATTRIBUTE_MAX_LENGTH: { int m = 0; for (int i = 0; i < p->na; i++) { int l = (int)strlen(p->a[i].name) + 1; if (l > m) m = l; } *v = m; return; }
    case GL_ACTIVE_UNIFORM_MAX_LENGTH: { int m = 0; for (int i = 0; i < p->nu; i++) { int l = (int)strlen(p->u[i].name) + 1 + (p->u[i].count > 1 ? 3 : 0); if (l > m) m = l; } *v = m; return; }
    }
    seterr(C, GL_INVALID_ENUM);
}
void ngl_glGetProgramInfoLog(unsigned pn, int bs, int *len, char *log) {
    CTXV prg *p = get_program(C, pn);
    if (!p) { seterr(C, get_shader(C, pn) ? GL_INVALID_OPERATION : GL_INVALID_VALUE); return; }
    copy_str(p->log, bs, len, log);
}
void ngl_glGetActiveAttrib(unsigned pn, unsigned idx, int bs, int *len, int *size, unsigned *type, char *name) {
    CTXV prg *p = get_program(C, pn);
    if (!p) { seterr(C, get_shader(C, pn) ? GL_INVALID_OPERATION : GL_INVALID_VALUE); return; }
    if (idx >= (unsigned)p->na) { seterr(C, GL_INVALID_VALUE); return; }
    copy_str(p->a[idx].name, bs, len, name);
    if (size) *size = 1;
    if (type) *type = p->a[idx].gltype;
}
void ngl_glGetActiveUniform(unsigned pn, unsigned idx, int bs, int *len, int *size, unsigned *type, char *name) {
    CTXV prg *p = get_program(C, pn);
    if (!p) { seterr(C, get_shader(C, pn) ? GL_INVALID_OPERATION : GL_INVALID_VALUE); return; }
    if (idx >= (unsigned)p->nu) { seterr(C, GL_INVALID_VALUE); return; }
    char nm[80];
    strcpy(nm, p->u[idx].name);
    if (p->u[idx].count > 1) strcat(nm, "[0]");
    copy_str(nm, bs, len, name);
    if (size) *size = p->u[idx].count;
    if (type) *type = p->u[idx].gltype;
}
int ngl_glGetAttribLocation(unsigned pn, const char *name) {
    CTX(-1) prg *p = get_program(C, pn);
    if (!p) { seterr(C, get_shader(C, pn) ? GL_INVALID_OPERATION : GL_INVALID_VALUE); return -1; }
    if (!p->linked) { seterr(C, GL_INVALID_OPERATION); return -1; }
    for (int i = 0; i < p->na; i++) if (!strcmp(p->a[i].name, name)) return p->a[i].loc;
    return -1;
}
int ngl_glGetUniformLocation(unsigned pn, const char *name) {
    CTX(-1) prg *p = get_program(C, pn);
    if (!p) { seterr(C, get_shader(C, pn) ? GL_INVALID_OPERATION : GL_INVALID_VALUE); return -1; }
    if (!p->linked) { seterr(C, GL_INVALID_OPERATION); return -1; }
    char base[72]; int elem = 0;
    strncpy(base, name, 71); base[71] = 0;
    char *br = strchr(base, '[');
    if (br) {
        char *e = strchr(br, ']');
        if (!e || e[1] != 0) return -1;
        *br = 0; elem = atoi(br + 1);
        if (elem < 0) return -1;
    }
    for (int i = 0; i < p->nu; i++) if (!strcmp(p->u[i].name, base)) {
        if (elem >= p->u[i].count) return -1;
        if (br && p->u[i].count == 1 && elem != 0) return -1;
        return p->u[i].loc + elem;
    }
    return -1;
}
/* uniform upload: kind 0 float, 1 int; n = components; mat = matrix size or 0 */
static int is_int_type(unsigned t) { return t == 0x1404 || (t >= 0x8B53 && t <= 0x8B55) || t == 0x8B5E || t == 0x8B60; }
static int is_bool_type(unsigned t) { return t >= 0x8B56 && t <= 0x8B59; }
static int is_sampler_type(unsigned t) { return t == 0x8B5E || t == 0x8B60; }
static int comps_of(unsigned t) {
    switch (t) {
    case 0x1406: case 0x1404: case 0x8B56: case 0x8B5E: case 0x8B60: return 1;
    case 0x8B50: case 0x8B53: case 0x8B57: return 2;
    case 0x8B51: case 0x8B54: case 0x8B58: return 3;
    case 0x8B52: case 0x8B55: case 0x8B59: return 4;
    }
    return 0;
}
static void set_uniform(int loc, int count, int n, int isint, int mat, const void *data) {
    CTXV
    prg *p = get_program(C, C->program);
    if (!p) { seterr(C, GL_INVALID_OPERATION); return; }
    if (loc == -1) return;
    if (loc < 0 || loc >= p->nlocs || count < 0) { seterr(C, loc < 0 || loc >= p->nlocs ? GL_INVALID_OPERATION : GL_INVALID_VALUE); return; }
    uent *u = &p->u[p->locmap[loc]];
    int elem = loc - u->loc;
    if (mat) {
        int need = mat == 2 ? 0x8B5A : mat == 3 ? 0x8B5B : 0x8B5C;
        if (u->gltype != (unsigned)need) { seterr(C, GL_INVALID_OPERATION); return; }
    } else {
        if (comps_of(u->gltype) != n) { seterr(C, GL_INVALID_OPERATION); return; }
        if (is_sampler_type(u->gltype) && !(isint && n == 1)) { seterr(C, GL_INVALID_OPERATION); return; }
        if (!is_bool_type(u->gltype) && (is_int_type(u->gltype) != isint)) { seterr(C, GL_INVALID_OPERATION); return; }
    }
    if (count > 1 && u->count == 1) { seterr(C, GL_INVALID_OPERATION); return; }
    if (elem + count > u->count) count = u->count - elem;
    int es = u->esize;
    for (int e = 0; e < count; e++) {
        float *dst = p->uvals + u->store + (elem + e) * es;
        for (int k = 0; k < es; k++) {
            float v = isint ? (float)((const int *)data)[e * es + k] : ((const float *)data)[e * es + k];
            if (is_bool_type(u->gltype)) v = v != 0;
            dst[k] = v;
        }
        if (is_sampler_type(u->gltype) && (dst[0] < 0 || dst[0] >= MAX_UNITS)) { seterr(C, GL_INVALID_VALUE); dst[0] = 0; }
    }
}
#define UF(N) \
    void ngl_glUniform##N##fv(int l, int c, const float *v) { set_uniform(l, c, N, 0, 0, v); } \
    void ngl_glUniform##N##iv(int l, int c, const int *v) { set_uniform(l, c, N, 1, 0, v); }
UF(1) UF(2) UF(3) UF(4)
void ngl_glUniform1f(int l, float x) { float v[1] = { x }; set_uniform(l, 1, 1, 0, 0, v); }
void ngl_glUniform2f(int l, float x, float y) { float v[2] = { x, y }; set_uniform(l, 1, 2, 0, 0, v); }
void ngl_glUniform3f(int l, float x, float y, float z) { float v[3] = { x, y, z }; set_uniform(l, 1, 3, 0, 0, v); }
void ngl_glUniform4f(int l, float x, float y, float z, float w) { float v[4] = { x, y, z, w }; set_uniform(l, 1, 4, 0, 0, v); }
void ngl_glUniform1i(int l, int x) { int v[1] = { x }; set_uniform(l, 1, 1, 1, 0, v); }
void ngl_glUniform2i(int l, int x, int y) { int v[2] = { x, y }; set_uniform(l, 1, 2, 1, 0, v); }
void ngl_glUniform3i(int l, int x, int y, int z) { int v[3] = { x, y, z }; set_uniform(l, 1, 3, 1, 0, v); }
void ngl_glUniform4i(int l, int x, int y, int z, int w) { int v[4] = { x, y, z, w }; set_uniform(l, 1, 4, 1, 0, v); }
static void umat(int l, int c, unsigned char tr, const float *v, int m) {
    if (tr) { CTXV seterr(C, GL_INVALID_VALUE); return; }
    set_uniform(l, c, m * m, 0, m, v);
}
void ngl_glUniformMatrix2fv(int l, int c, unsigned char t, const float *v) { umat(l, c, t, v, 2); }
void ngl_glUniformMatrix3fv(int l, int c, unsigned char t, const float *v) { umat(l, c, t, v, 3); }
void ngl_glUniformMatrix4fv(int l, int c, unsigned char t, const float *v) { umat(l, c, t, v, 4); }
static uent *uniform_at(ngl_ctx *C, prg *p, int loc) {
    if (!p || !p->linked || loc < 0 || loc >= p->nlocs) { seterr(C, GL_INVALID_OPERATION); return NULL; }
    return &p->u[p->locmap[loc]];
}
void ngl_glGetUniformfv(unsigned pn, int loc, float *out) {
    CTXV prg *p = get_program(C, pn); uent *u = uniform_at(C, p, loc);
    if (!u) return;
    const float *s = p->uvals + u->store + (loc - u->loc) * u->esize;
    for (int k = 0; k < u->esize; k++) out[k] = s[k];
}
void ngl_glGetUniformiv(unsigned pn, int loc, int *out) {
    CTXV prg *p = get_program(C, pn); uent *u = uniform_at(C, p, loc);
    if (!u) return;
    const float *s = p->uvals + u->store + (loc - u->loc) * u->esize;
    for (int k = 0; k < u->esize; k++) out[k] = (int)s[k];
}

/* ---------------------------------------------------------- vertex arrays */
void ngl_glVertexAttribPointer(unsigned idx, int size, unsigned type, unsigned char norm, int stride, const void *ptr) {
    CTXV
    if (idx >= MAX_ATTRIBS || size < 1 || size > 4 || stride < 0) { seterr(C, GL_INVALID_VALUE); return; }
    if (type != GL_BYTE && type != GL_UNSIGNED_BYTE && type != GL_SHORT && type != GL_UNSIGNED_SHORT && type != GL_FLOAT && type != GL_FIXED) { seterr(C, GL_INVALID_ENUM); return; }
    vattr *a = &cur_vao(C)->at[idx];
    a->size = size; a->type = type; a->normalized = norm != 0; a->stride = stride; a->ptr = ptr; a->buffer = C->array_buffer;
}
void ngl_glEnableVertexAttribArray(unsigned idx) { CTXV if (idx >= MAX_ATTRIBS) { seterr(C, GL_INVALID_VALUE); return; } cur_vao(C)->at[idx].enabled = 1; }
void ngl_glDisableVertexAttribArray(unsigned idx) { CTXV if (idx >= MAX_ATTRIBS) { seterr(C, GL_INVALID_VALUE); return; } cur_vao(C)->at[idx].enabled = 0; }
static void vattr_set(unsigned idx, float x, float y, float z, float w) {
    CTXV if (idx >= MAX_ATTRIBS) { seterr(C, GL_INVALID_VALUE); return; }
    C->gattr[idx][0] = x; C->gattr[idx][1] = y; C->gattr[idx][2] = z; C->gattr[idx][3] = w;
}
void ngl_glVertexAttrib1f(unsigned i, float x) { vattr_set(i, x, 0, 0, 1); }
void ngl_glVertexAttrib2f(unsigned i, float x, float y) { vattr_set(i, x, y, 0, 1); }
void ngl_glVertexAttrib3f(unsigned i, float x, float y, float z) { vattr_set(i, x, y, z, 1); }
void ngl_glVertexAttrib4f(unsigned i, float x, float y, float z, float w) { vattr_set(i, x, y, z, w); }
void ngl_glVertexAttrib1fv(unsigned i, const float *v) { vattr_set(i, v[0], 0, 0, 1); }
void ngl_glVertexAttrib2fv(unsigned i, const float *v) { vattr_set(i, v[0], v[1], 0, 1); }
void ngl_glVertexAttrib3fv(unsigned i, const float *v) { vattr_set(i, v[0], v[1], v[2], 1); }
void ngl_glVertexAttrib4fv(unsigned i, const float *v) { vattr_set(i, v[0], v[1], v[2], v[3]); }
void ngl_glGetVertexAttribiv(unsigned idx, unsigned pname, int *p) {
    CTXV if (idx >= MAX_ATTRIBS) { seterr(C, GL_INVALID_VALUE); return; }
    vattr *a = &cur_vao(C)->at[idx];
    switch (pname) {
    case GL_VERTEX_ATTRIB_ARRAY_ENABLED: *p = a->enabled; return;
    case GL_VERTEX_ATTRIB_ARRAY_SIZE: *p = a->size; return;
    case GL_VERTEX_ATTRIB_ARRAY_STRIDE: *p = a->stride; return;
    case GL_VERTEX_ATTRIB_ARRAY_TYPE: *p = (int)a->type; return;
    case GL_VERTEX_ATTRIB_ARRAY_NORMALIZED: *p = a->normalized; return;
    case GL_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING: *p = (int)a->buffer; return;
    case GL_CURRENT_VERTEX_ATTRIB: for (int k = 0; k < 4; k++) p[k] = (int)C->gattr[idx][k]; return;
    }
    seterr(C, GL_INVALID_ENUM);
}
void ngl_glGetVertexAttribfv(unsigned idx, unsigned pname, float *p) {
    CTXV if (idx >= MAX_ATTRIBS) { seterr(C, GL_INVALID_VALUE); return; }
    if (pname == GL_CURRENT_VERTEX_ATTRIB) { for (int k = 0; k < 4; k++) p[k] = C->gattr[idx][k]; return; }
    int v = 0; ngl_glGetVertexAttribiv(idx, pname, &v); *p = (float)v;
}
void ngl_glGetVertexAttribPointerv(unsigned idx, unsigned pname, void **p) {
    CTXV if (idx >= MAX_ATTRIBS) { seterr(C, GL_INVALID_VALUE); return; }
    if (pname != GL_VERTEX_ATTRIB_ARRAY_POINTER) { seterr(C, GL_INVALID_ENUM); return; }
    *p = (void *)cur_vao(C)->at[idx].ptr;
}

/* ------------------------------------------------------------- sampling */
typedef struct draw_env { ngl_ctx *C; prg *p; tex *units[MAX_UNITS][2]; int complete[MAX_UNITS][2]; } draw_env;

static inline __attribute__((always_inline)) int wrap_coord(int i, int n, unsigned mode) {
    if (mode == GL_REPEAT) { i %= n; if (i < 0) i += n; return i; }
    if (mode == GL_MIRRORED_REPEAT) {
        int period = 2 * n; int m = i % period; if (m < 0) m += period;
        return m < n ? m : period - 1 - m;
    }
    return i < 0 ? 0 : i >= n ? n - 1 : i;
}
static void texel(const uint8_t *img, int w, int x, int y, float out[4]) {
    const uint8_t *p = img + ((long)y * w + x) * 4;
    out[0] = p[0] * (1.f / 255); out[1] = p[1] * (1.f / 255); out[2] = p[2] * (1.f / 255); out[3] = p[3] * (1.f / 255);
}
/* NEON bilinear sampling (D-032): the same float operations in the same order as the scalar
 * code, the four channels at a time. (Varying interpolation in NEON was measured and dropped:
 * with the usual 2 + 4 varyings it ran more instructions than the scalar loop.) Advanced SIMD on ARMv7 always flushes denormals to zero and returns the
 * default NaN, so a call whose inputs could produce a denormal or a NaN takes the scalar path.
 * ngl_neon_disable (probe word "noneon") forces scalar everywhere; ngl_neon_check > 0
 * ("neonchk") also runs the scalar code and reports whether the bits match. */
int ngl_neon_disable;
int ngl_neon_check;
void (*ngl_neon_report)(int what, int same);   /* what: 0 bilinear */
unsigned long ngl_neon_fallback;
#if defined(__ARM_NEON) && !defined(NGL_NO_NEON)
#include <arm_neon.h>
#define NGL_NEON 1
static inline float32x4_t texel4(const uint8_t *img, int w, int x, int y) {
    const uint8_t *p = img + ((long)y * w + x) * 4;
    uint32_t u; memcpy(&u, p, 4);
    uint32x4_t q = vmovl_u16(vget_low_u16(vmovl_u8(vreinterpret_u8_u32(vdup_n_u32(u)))));
    return vmulq_n_f32(vcvtq_f32_u32(q), 1.f / 255);   /* exact u8 -> float, then the same multiply */
}
/* two horizontally adjacent texels (x, x + 1 in one row): one 8-byte load */
static inline void texel4x2(const uint8_t *img, int w, int x, int y, float32x4_t *t0, float32x4_t *t1) {
    uint16x8_t h = vmovl_u8(vld1_u8(img + ((long)y * w + x) * 4));
    *t0 = vmulq_n_f32(vcvtq_f32_u32(vmovl_u16(vget_low_u16(h))), 1.f / 255);
    *t1 = vmulq_n_f32(vcvtq_f32_u32(vmovl_u16(vget_high_u16(h))), 1.f / 255);
}
#endif
static void sample_level_c(const tex *t, int face, int lvl, float s, float tt, int linear, float out[4]);
static void sample_level(const tex *t, int face, int lvl, float s, float tt, int linear, float out[4]) {
#ifdef NGL_NEON
    if (linear && !ngl_neon_disable) {
        const uint8_t *img = t->img[face][lvl];
        int w = t->w[face][lvl], h = t->h[face][lvl];
        float u = s * w - 0.5f, v = tt * h - 0.5f;
        uint32_t ub, vb; memcpy(&ub, &u, 4); memcpy(&vb, &v, 4);
        if ((ub & 0x7fffffffu) < 0x4e800000u && (vb & 0x7fffffffu) < 0x4e800000u) {   /* |u|, |v| < 2^30; not NaN */
        /* (int)floorf(u) without the libm call: truncate, then step down for negative fractions.
         * Exact for |u| < 2^30. */
        int xi = (int)u, yi = (int)v;
        int x0 = xi - (u < (float)xi), y0 = yi - (v < (float)yi);
        float a = u - x0, b = v - y0;
        /* a, b are 0 or in [1e-12, 1): then 1-a, 1-b >= 2^-24 (the float below 1 is 1-2^-24),
         * every weight is 0 or >= 1e-24, texels are 0 or >= 1/255, so every product and partial
         * sum is 0 or normal. a and b are never negative, so their bits order like their values;
         * NaN and infinity have bits >= 1.0f and fail. */
        uint32_t ab, bb; memcpy(&ab, &a, 4); memcpy(&bb, &b, 4);
        if ((ab == 0 || ab - 0x2b8cbcccu < 0x3f800000u - 0x2b8cbcccu) &&
            (bb == 0 || bb - 0x2b8cbcccu < 0x3f800000u - 0x2b8cbcccu)) {
            /* wrap_coord(i, n, any mode) is i for 0 <= i < n: inside the texture no wrap is needed */
            int xa, xb, ya, yb;
            if ((unsigned)x0 < (unsigned)(w - 1)) { xa = x0; xb = x0 + 1; }
            else { xa = wrap_coord(x0, w, t->wrap_s); xb = wrap_coord(x0 + 1, w, t->wrap_s); }
            if ((unsigned)y0 < (unsigned)(h - 1)) { ya = y0; yb = y0 + 1; }
            else { ya = wrap_coord(y0, h, t->wrap_t); yb = wrap_coord(y0 + 1, h, t->wrap_t); }
            float w00 = (1 - a) * (1 - b), w10 = a * (1 - b), w01 = (1 - a) * b, w11 = a * b;
            float32x4_t t00, t10, t01, t11;
            if (xb == xa + 1) { texel4x2(img, w, xa, ya, &t00, &t10); texel4x2(img, w, xa, yb, &t01, &t11); }
            else { t00 = texel4(img, w, xa, ya); t10 = texel4(img, w, xb, ya); t01 = texel4(img, w, xa, yb); t11 = texel4(img, w, xb, yb); }
            float32x4_t r = vmulq_n_f32(t00, w00);
            r = vaddq_f32(r, vmulq_n_f32(t10, w10));
            r = vaddq_f32(r, vmulq_n_f32(t01, w01));
            r = vaddq_f32(r, vmulq_n_f32(t11, w11));
            vst1q_f32(out, r);
            if (ngl_neon_check > 0) {
                float ref[4]; ngl_neon_check--;
                sample_level_c(t, face, lvl, s, tt, linear, ref);
                if (ngl_neon_report) ngl_neon_report(0, !memcmp(ref, out, sizeof ref));
            }
            return;
        }
        }
        ngl_neon_fallback++;   /* bilinear call the guard sent to the scalar code */
    }
#endif
    sample_level_c(t, face, lvl, s, tt, linear, out);
}
static void sample_level_c(const tex *t, int face, int lvl, float s, float tt, int linear, float out[4]) {
    const uint8_t *img = t->img[face][lvl];
    int w = t->w[face][lvl], h = t->h[face][lvl];
    if (!linear) {
        int x = (int)floorf(s * w), y = (int)floorf(tt * h);
        texel(img, w, wrap_coord(x, w, t->wrap_s), wrap_coord(y, h, t->wrap_t), out);
        return;
    }
    float u = s * w - 0.5f, v = tt * h - 0.5f;
    int x0 = (int)floorf(u), y0 = (int)floorf(v);
    float a = u - x0, b = v - y0;
    int xa = wrap_coord(x0, w, t->wrap_s), xb = wrap_coord(x0 + 1, w, t->wrap_s);
    int ya = wrap_coord(y0, h, t->wrap_t), yb = wrap_coord(y0 + 1, h, t->wrap_t);
    float t00[4], t10[4], t01[4], t11[4];
    texel(img, w, xa, ya, t00); texel(img, w, xb, ya, t10); texel(img, w, xa, yb, t01); texel(img, w, xb, yb, t11);
    for (int k = 0; k < 4; k++) out[k] = (1 - a) * (1 - b) * t00[k] + a * (1 - b) * t10[k] + (1 - a) * b * t01[k] + a * b * t11[k];
}
static void sampler_cb(void *user, int unit, int kind, const float *coord, float bias, float lod, float out[4]) {
    draw_env *E = (draw_env *)user;
    out[0] = out[1] = out[2] = 0; out[3] = 1;
    if (unit < 0 || unit >= MAX_UNITS) return;
    tex *t = E->units[unit][kind];
    if (!t || !E->complete[unit][kind]) return;   /* incomplete texture samples (0,0,0,1) */
    int face = 0; float s, tt;
    if (kind == 1) {
        float x = coord[0], y = coord[1], z = coord[2], ax = fabsf(x), ay = fabsf(y), az = fabsf(z), sc, tc, ma;
        if (ax >= ay && ax >= az) { ma = ax; if (x > 0) { face = 0; sc = -z; tc = -y; } else { face = 1; sc = z; tc = -y; } }
        else if (ay >= az) { ma = ay; if (y > 0) { face = 2; sc = x; tc = z; } else { face = 3; sc = x; tc = -z; } }
        else { ma = az; if (z > 0) { face = 4; sc = x; tc = -y; } else { face = 5; sc = -x; tc = -y; } }
        if (ma == 0) return;
        s = 0.5f * (sc / ma + 1.f); tt = 0.5f * (tc / ma + 1.f);
    } else { s = coord[0]; tt = coord[1]; }
    (void)bias;
    int lvl = 0;
    int mip = mip_filter(t->min_f);
    if (lod >= 0 && mip) {
        lvl = (int)(lod + 0.5f);
        int maxl = 0; while (maxl + 1 < MAX_LEVELS && t->img[face][maxl + 1]) maxl++;
        if (lvl > maxl) lvl = maxl;
    }
    int linear;
    if (lod > 0) linear = t->min_f == GL_LINEAR || t->min_f == GL_LINEAR_MIPMAP_NEAREST || t->min_f == GL_LINEAR_MIPMAP_LINEAR;
    else linear = t->mag_f == GL_LINEAR;
    sample_level(t, face, lvl, s, tt, linear, out);
}

/* ---------------------------------------------------------- attribute fetch */
static int type_size(unsigned t) { return t == GL_BYTE || t == GL_UNSIGNED_BYTE ? 1 : t == GL_SHORT || t == GL_UNSIGNED_SHORT ? 2 : 4; }
static int fetch_attr(ngl_ctx *C, const vattr *a, unsigned idx, int loc, float out[4]) {
    if (!a->enabled) { memcpy(out, C->gattr[loc], sizeof(float) * 4); return 1; }
    const uint8_t *base;
    long avail;
    if (a->buffer) {
        buf *b = buf_obj(C, a->buffer, 0);
        if (!b || !b->data) return 0;
        base = b->data + (uintptr_t)a->ptr;
        avail = b->size - (long)(uintptr_t)a->ptr;
    } else { base = (const uint8_t *)a->ptr; avail = -1; if (!base) return 0; }
    int es = type_size(a->type);
    long stride = a->stride ? a->stride : (long)es * a->size;
    long off = (long)idx * stride;
    if (avail >= 0 && off + (long)es * a->size > avail) return 0;
    const uint8_t *p = base + off;
    out[0] = 0; out[1] = 0; out[2] = 0; out[3] = 1;
    for (int k = 0; k < a->size; k++) {
        float v;
        switch (a->type) {
        case GL_BYTE: { int8_t x; memcpy(&x, p + k, 1); v = a->normalized ? (2.f * x + 1.f) / 255.f : x; break; }
        case GL_UNSIGNED_BYTE: v = a->normalized ? p[k] / 255.f : p[k]; break;
        case GL_SHORT: { int16_t x; memcpy(&x, p + 2 * k, 2); v = a->normalized ? (2.f * x + 1.f) / 65535.f : x; break; }
        case GL_UNSIGNED_SHORT: { uint16_t x; memcpy(&x, p + 2 * k, 2); v = a->normalized ? x / 65535.f : x; break; }
        case GL_FIXED: { int32_t x; memcpy(&x, p + 4 * k, 4); v = x / 65536.f; break; }
        default: memcpy(&v, p + 4 * k, 4); break;
        }
        out[k] = v;
    }
    return 1;
}

/* ------------------------------------------------------------ rasterizer */
typedef struct vout { float clip[4]; float psize; float *var; } vout;
typedef struct rstate {
    ngl_ctx *C; prg *p; rtarget T;
    ngsl_shader *FS; float *FR; ngsl_env env; draw_env *E;
    int x0, y0, x1, y1;   /* clip rect: viewport ∩ fb ∩ scissor */
    int nvary;
    int frag_reads_coord;
    int rect_tri;         /* stats: this triangle is half of a screen-aligned rectangle */
    int ctex;             /* FS is out = vec4 * texture2D(unit, uv): run without the VM (ngsl_match_ctex) */
    ngsl_ctex cm; const tex *ct; int clin;   /* its registers, the bound texture (NULL: samples 0,0,0,1), GL_LINEAR */
    int blendfast;        /* common UI blend: GL_ONE / GL_ONE_MINUS_SRC_ALPHA, GL_FUNC_ADD, full mask */
} rstate;
int ngl_ctex_disable;    /* nonzero: always run the VM (A/B) */
int ngl_ctex_check;      /* > 0: also run the VM on a copy and compare, this many fragments */
void (*ngl_ctex_report)(int same);
int ngl_clearfast_disable;  /* A/B: disable full-mask 32-bit clear */
int ngl_blendfast_disable;  /* A/B: disable GL_ONE/GL_ONE_MINUS_SRC_ALPHA blend fast path */

static float bf(unsigned f, int ch, const float *s, const float *d, const float *k) {
    switch (f) {
    case GL_ZERO: return 0; case GL_ONE: return 1;
    case GL_SRC_COLOR: return s[ch]; case GL_ONE_MINUS_SRC_COLOR: return 1 - s[ch];
    case GL_DST_COLOR: return d[ch]; case GL_ONE_MINUS_DST_COLOR: return 1 - d[ch];
    case GL_SRC_ALPHA: return s[3]; case GL_ONE_MINUS_SRC_ALPHA: return 1 - s[3];
    case GL_DST_ALPHA: return d[3]; case GL_ONE_MINUS_DST_ALPHA: return 1 - d[3];
    case GL_CONSTANT_COLOR: return k[ch]; case GL_ONE_MINUS_CONSTANT_COLOR: return 1 - k[ch];
    case GL_CONSTANT_ALPHA: return k[3]; case GL_ONE_MINUS_CONSTANT_ALPHA: return 1 - k[3];
    case GL_SRC_ALPHA_SATURATE: { if (ch == 3) return 1; float a = s[3], b = 1 - d[3]; return a < b ? a : b; }
    }
    return 0;
}
static int cmp(unsigned f, float a, float b) {
    switch (f) {
    case GL_NEVER: return 0; case GL_LESS: return a < b; case GL_EQUAL: return a == b; case GL_LEQUAL: return a <= b;
    case GL_GREATER: return a > b; case GL_NOTEQUAL: return a != b; case GL_GEQUAL: return a >= b;
    }
    return 1;
}
static uint8_t sop(unsigned op, uint8_t v, uint8_t ref) {
    switch (op) {
    case GL_ZERO: return 0; case GL_REPLACE: return ref; case GL_INCR: return v == 255 ? 255 : v + 1;
    case GL_DECR: return v == 0 ? 0 : v - 1; case GL_INVERT: return (uint8_t)~v;
    case GL_INCR_WRAP: return (uint8_t)(v + 1); case GL_DECR_WRAP: return (uint8_t)(v - 1);
    }
    return v;
}
static void stencil_write(ngl_ctx *C, uint8_t *s, unsigned op, int back) {
    uint8_t ref = (uint8_t)(C->st_ref[back] < 0 ? 0 : C->st_ref[back] > 255 ? 255 : C->st_ref[back]);
    uint8_t nv = sop(op, *s, ref), wm = (uint8_t)C->st_wmask[back];
    *s = (uint8_t)((*s & ~wm) | (nv & wm));
}

static unsigned long long *g_pk_cur;
/* shade and write one fragment; vars already interpolated into the FS inputs */
static void fragment(rstate *R, int x, int y, float z, float invw, int front, const float *pc) {
    ngl_ctx *C = R->C;
    ngsl_shader *FS = R->FS;
    float *FR = R->FR;
    long pix = (long)y * R->T.w + x;
    int back = !front;
    C->st.fragments++;
    if (g_pk_cur) ++*g_pk_cur;
    if (R->rect_tri) { C->st.rect_frags++; if (FS->ncode <= NGL_SIMPLE_FS) C->st.simple_frags++; }
    if (FS->fragcoord_off >= 0) { FR[FS->fragcoord_off] = x + 0.5f; FR[FS->fragcoord_off + 1] = y + 0.5f; FR[FS->fragcoord_off + 2] = z; FR[FS->fragcoord_off + 3] = invw; }
    if (FS->frontfacing_off >= 0) FR[FS->frontfacing_off] = (float)front;
    if (FS->pointcoord_off >= 0 && pc) { FR[FS->pointcoord_off] = pc[0]; FR[FS->pointcoord_off + 1] = pc[1]; }
    int rc;
    if (R->ctex) {
        /* exactly TEX2D then MUL: sampler_cb with lod -1 is sample_level on level 0 with the
         * magnification filter, or (0,0,0,1) for a missing/incomplete texture */
        float *t = FR + R->cm.tex, ref[4]; int chk = ngl_ctex_check > 0;
        if (chk) {   /* reference: the VM on a copy of the register file */
            ngl_ctex_check--;
            float *cp = (float *)malloc(sizeof(float) * (size_t)FS->nregs);
            if (cp) { memcpy(cp, FR, sizeof(float) * (size_t)FS->nregs); (void)ngsl_exec(FS, cp, &R->env); memcpy(ref, cp + R->cm.out, sizeof ref); free(cp); } else chk = 0;
        }
        t[0] = t[1] = t[2] = 0; t[3] = 1;
        if (R->ct) sample_level(R->ct, 0, 0, FR[R->cm.uv], FR[R->cm.uv + 1], R->clin, t);
        float *o = FR + R->cm.out; const float *a = FR + R->cm.a, *b = FR + R->cm.b;
        o[0] = a[0] * b[0]; o[1] = a[1] * b[1]; o[2] = a[2] * b[2]; o[3] = a[3] * b[3];
        if (chk && ngl_ctex_report) ngl_ctex_report(!memcmp(ref, o, sizeof ref));
        ++g_pf.fs_exec; rc = 0;
        goto shaded;
    }
#ifdef NB05_PROF
    if (g_nbp_fs) g_nbp_fs->frags++;
    if (NB05_TRACE_ON && ngl_fs_trace_hook && g_nbp_fs && (g_pf.fs_exec % 61u) == 7u && g_nbp_ntr[g_nbp_fs - g_nbp] < 128 && R->env.sample) {
        static float rin[4096]; nb05_tr t; t.env = &R->env; t.n = 0;
        if (FS->nregs <= 4096) {
            memcpy(rin, FR, sizeof(float) * (size_t)FS->nregs);
            ngsl_env e2 = { &t, nb05_tr_sample };
            ++g_pf.fs_exec; rc = ngsl_exec(FS, FR, &e2);
            if (t.n <= NB05_TRS) { g_nbp_ntr[g_nbp_fs - g_nbp]++; ngl_fs_trace_hook(FS->phash, FS->nregs, rin, FR, rc, t.n, &t.s[0][0]); }
            goto nb05_traced;
        }
    }
    if ((++g_pf.fs_exec & 63u) == 0 && g_clk) {
        unsigned t0 = g_clk(); rc = ngsl_exec(FS, FR, &R->env); unsigned t1 = g_clk();
        unsigned c0 = g_clk(), c1 = g_clk();   /* timer cost of one interval, subtracted offline */
        g_pf.fs_sample_us += (t1 - t0) / g_tpu; g_pf.fs_sampled++;
        if (g_nbp_fs) { g_nbp_fs->sus += (t1 - t0) / g_tpu; g_nbp_fs->sfr++; g_nbp_fs->stk += t1 - t0; g_nbp_fs->ctk += c1 - c0; }
    }
#else
    if ((++g_pf.fs_exec & 63u) == 0 && g_clk) { unsigned t0 = pf_now(); rc = ngsl_exec(FS, FR, &R->env); g_pf.fs_sample_us += pf_us(t0) ; g_pf.fs_sampled++; }
#endif
    else rc = ngsl_exec(FS, FR, &R->env);
#ifdef NB05_PROF
nb05_traced:
#endif
shaded:
    C->st.shaded++;
    if (rc != 0) { if (rc < 0) ngl_logf_once("fsfault", "[NGL] fragment shader VM fault (runaway loop or bad code)"); C->st.discarded++; return; }
    /* stencil + depth */
    if (C->en_stencil && R->T.stencil) {
        uint8_t *s = &R->T.stencil[pix];
        int ref = C->st_ref[back]; unsigned m = C->st_vmask[back];
        if (!cmp(C->st_func[back], (float)((unsigned)ref & m & 255u), (float)(*s & m))) { stencil_write(C, s, C->st_fail[back], back); return; }
    }
    if (C->en_depth && R->T.depth) {
        float *d = &R->T.depth[pix];
        float zz = z < 0 ? 0 : z > 1 ? 1 : z;
        if (!cmp(C->depth_func, zz, *d)) {
            if (C->en_stencil && R->T.stencil) stencil_write(C, &R->T.stencil[pix], C->st_zfail[back], back);
            return;
        }
        if (C->depth_mask) *d = zz;
    }
    if (C->en_stencil && R->T.stencil) stencil_write(C, &R->T.stencil[pix], C->st_zpass[back], back);
    if (!R->T.color) return;
    const float *src = FR + (FS->writes_fragdata ? FS->fragdata_off : FS->fragcolor_off);
    uint8_t *dp = R->T.color + pix * 4;
    float s[4], out[4];
    for (int k = 0; k < 4; k++) s[k] = src[k] < 0 ? 0 : src[k] > 1 ? 1 : src[k];
    if (C->en_blend) {
        float d[4] = { dp[0] / 255.f, dp[1] / 255.f, dp[2] / 255.f, dp[3] / 255.f };
        if (R->blendfast) {
            /* GL_ONE / GL_ONE_MINUS_SRC_ALPHA, GL_FUNC_ADD: sf=1, df=1-srcA.
             * Same arithmetic order and f2u8 conversion as the generic path. */
            float a = 1.f - s[3];
            out[0] = s[0] + d[0] * a; out[1] = s[1] + d[1] * a;
            out[2] = s[2] + d[2] * a; out[3] = s[3] + d[3] * a;
        } else for (int k = 0; k < 4; k++) {
            int a = k == 3;
            float sf = bf(C->blend_src[a], k, s, d, C->blend_c), df = bf(C->blend_dst[a], k, s, d, C->blend_c);
            float v;
            switch (C->blend_eq[a]) {
            case GL_FUNC_SUBTRACT: v = s[k] * sf - d[k] * df; break;
            case GL_FUNC_REVERSE_SUBTRACT: v = d[k] * df - s[k] * sf; break;
            case GL_MIN_EXT: v = s[k] < d[k] ? s[k] : d[k]; break;
            case GL_MAX_EXT: v = s[k] > d[k] ? s[k] : d[k]; break;
            default: v = s[k] * sf + d[k] * df;
            }
            out[k] = v;
        }
    } else memcpy(out, s, sizeof out);
    for (int k = 0; k < 4; k++) if (C->cmask[k]) dp[k] = f2u8(out[k]);
}

static void to_window(rstate *R, const float *clip, float *wx, float *wy, float *wz, float *iw) {
    ngl_ctx *C = R->C;
    float w = clip[3], inv = 1.f / w;
    *wx = (clip[0] * inv + 1.f) * 0.5f * C->vp[2] + C->vp[0];
    *wy = (clip[1] * inv + 1.f) * 0.5f * C->vp[3] + C->vp[1];
    *wz = clip[2] * inv * 0.5f * (C->dr[1] - C->dr[0]) + 0.5f * (C->dr[1] + C->dr[0]);
    *iw = inv;
}

/* Vertices are snapped to a 1/256 px grid and edge functions are evaluated in
 * 64-bit integers, so a shared edge evaluates to exactly opposite values in the
 * two triangles: with the top-left rule every pixel centre on a shared edge is
 * covered exactly once (no cracks, no double blending). */
/* int64 -> float without the compiler-rt helper (__floatdisf): the guest dylib
 * links against a stub libSystem and keeps its runtime imports to libc/libm. */
static float i64f(int64_t v) {
    int neg = v < 0; uint64_t u = neg ? (uint64_t)0 - (uint64_t)v : (uint64_t)v;
    float f = (float)(uint32_t)(u >> 32) * 4294967296.f + (float)(uint32_t)u;
    return neg ? -f : f;
}
#define SUBPIX 10   /* Apple's GLES2 reports GL_SUBPIXEL_BITS = 10 (measured) */
/* Rectangle census (ngl_rect_report): which shaders and blend states the screen-aligned
 * rectangles use, to decide what a 2D-blitter path must cover. Per process, 32 keys
 * (program hash, or the shader object when unhashed, x blend state). */
typedef struct rect_key { const ngsl_shader *fs; uint64_t phash; int ncode, tex, blend; unsigned bs, bd;
                          unsigned long long px; unsigned tris, aligned; int w, h;
                          int x, y, tw, th; unsigned minf, magf; float uv[4]; int nvary; } rect_key;
static rect_key g_rk[32]; static int g_nrk; static unsigned long long g_rk_other;
static void rect_hist_note(rstate *R, const int64_t *X, const int64_t *Y, int64_t area2, const vout *const *V) {
    ngl_ctx *C = R->C; const ngsl_shader *FS = R->FS;
    int tex = 0;
    for (int i = 0; i < FS->nuniforms; i++) if (FS->uniforms[i].gltype == 0x8B5E || FS->uniforms[i].gltype == 0x8B60) tex = 1;
    unsigned bs = C->en_blend ? C->blend_src[0] : 0, bd = C->en_blend ? C->blend_dst[0] : 0;
    int64_t a = area2 < 0 ? -area2 : area2;
    unsigned long long px = (unsigned long long)(a >> (2 * SUBPIX + 1));   /* triangle area in pixels */
    int64_t mnx = X[0], mxx = X[0], mny = Y[0], mxy = Y[0];
    for (int i = 1; i < 3; i++) { if (X[i] < mnx) mnx = X[i]; if (X[i] > mxx) mxx = X[i]; if (Y[i] < mny) mny = Y[i]; if (Y[i] > mxy) mxy = Y[i]; }
    int al = !((mnx | mxx | mny | mxy) & ((1 << SUBPIX) - 1));
    rect_key *k = NULL;
    for (int i = 0; i < g_nrk; i++) if ((FS->phash ? g_rk[i].phash == FS->phash : g_rk[i].fs == FS) && g_rk[i].blend == C->en_blend && g_rk[i].bs == bs && g_rk[i].bd == bd) { k = &g_rk[i]; break; }
    if (!k && g_nrk < 32) { k = &g_rk[g_nrk++]; k->fs = FS; k->phash = FS->phash; k->ncode = FS->ncode; k->tex = tex; k->blend = C->en_blend; k->bs = bs; k->bd = bd; }
    if (!k) { g_rk_other += px; return; }
    k->px += px; k->tris++; k->aligned += (unsigned)al;
    k->w = (int)((mxx - mnx) >> SUBPIX); k->h = (int)((mxy - mny) >> SUBPIX);
    /* last rectangle's placement, the 2D texture on unit 0 and the range of the first two
     * varyings (the texture coordinates in a one-texture shader): enough to tell a 1:1 copy
     * from a scaled one */
    k->x = (int)(mnx >> SUBPIX); k->y = (int)(mny >> SUBPIX); k->nvary = R->nvary;
    struct tex *t = R->E ? R->E->units[0][0] : NULL;
    k->tw = t ? t->w[0][0] : 0; k->th = t ? t->h[0][0] : 0; k->minf = t ? t->min_f : 0; k->magf = t ? t->mag_f : 0;
    if (R->nvary >= 2) {
        k->uv[0] = k->uv[1] = V[0]->var[0]; k->uv[2] = k->uv[3] = V[0]->var[1];
        for (int i = 1; i < 3; i++) {
            if (V[i]->var[0] < k->uv[0]) k->uv[0] = V[i]->var[0]; if (V[i]->var[0] > k->uv[1]) k->uv[1] = V[i]->var[0];
            if (V[i]->var[1] < k->uv[2]) k->uv[2] = V[i]->var[1]; if (V[i]->var[1] > k->uv[3]) k->uv[3] = V[i]->var[1];
        }
    }
}
static int rk_put(char *b, int n, int cap, const char *s) { while (*s && n < cap - 1) b[n++] = *s++; b[n] = 0; return n; }
static int rk_num(char *b, int n, int cap, unsigned long long v, int base);
static int rk_sint(char *b, int n, int cap, long v) { if (v < 0) { n = rk_put(b, n, cap, "-"); v = -v; } return rk_num(b, n, cap, (unsigned long long)v, 10); }
static int rk_num(char *b, int n, int cap, unsigned long long v, int base) {
    char d[24]; int m = 0; do { d[m++] = "0123456789abcdef"[v % (unsigned)base]; v /= (unsigned)base; } while (v && m < 23);
    while (m && n < cap - 1) b[n++] = d[--m]; b[n] = 0; return n;
}
int ngl_rect_report(int i, char *b, int cap) {
    if (cap < 2) return 0;
    if (i == 0) {   /* sort by pixels, largest first */
        for (int a = 1; a < g_nrk; a++) for (int j = a; j > 0 && g_rk[j].px > g_rk[j - 1].px; j--) { rect_key t = g_rk[j]; g_rk[j] = g_rk[j - 1]; g_rk[j - 1] = t; }
    }
    if (i >= g_nrk) { if (i == g_nrk && g_rk_other) { int n = rk_put(b, 0, cap, "other px "); rk_num(b, n, cap, g_rk_other, 10); return 1; } return 0; }
    rect_key *k = &g_rk[i]; int n = 0;
    n = rk_put(b, n, cap, "px "); n = rk_num(b, n, cap, k->px, 10);
    n = rk_put(b, n, cap, " tris "); n = rk_num(b, n, cap, k->tris, 10);
    n = rk_put(b, n, cap, " aligned "); n = rk_num(b, n, cap, k->aligned, 10);
    n = rk_put(b, n, cap, " fs "); n = rk_num(b, n, cap, k->phash, 16);
    n = rk_put(b, n, cap, " ncode "); n = rk_num(b, n, cap, (unsigned)k->ncode, 10);
    n = rk_put(b, n, cap, k->tex ? " tex" : " solid");
    n = rk_put(b, n, cap, k->blend ? " blend " : " noblend"); if (k->blend) { n = rk_num(b, n, cap, k->bs, 16); n = rk_put(b, n, cap, "/"); n = rk_num(b, n, cap, k->bd, 16); }
    n = rk_put(b, n, cap, " last "); n = rk_num(b, n, cap, (unsigned)k->w, 10); n = rk_put(b, n, cap, "x"); n = rk_num(b, n, cap, (unsigned)k->h, 10);
    n = rk_put(b, n, cap, " at "); n = rk_sint(b, n, cap, k->x); n = rk_put(b, n, cap, ","); n = rk_sint(b, n, cap, k->y);
    if (k->tw) {
        n = rk_put(b, n, cap, " unit0 "); n = rk_num(b, n, cap, (unsigned)k->tw, 10); n = rk_put(b, n, cap, "x"); n = rk_num(b, n, cap, (unsigned)k->th, 10);
        n = rk_put(b, n, cap, " min/mag "); n = rk_num(b, n, cap, k->minf, 16); n = rk_put(b, n, cap, "/"); n = rk_num(b, n, cap, k->magf, 16);
    }
    if (k->nvary >= 2) {   /* x10000 */
        n = rk_put(b, n, cap, " uv*1e4 ");
        for (int q = 0; q < 4; q++) { if (q) n = rk_put(b, n, cap, q == 2 ? " " : ".."); n = rk_sint(b, n, cap, (long)(k->uv[q] * 10000.f)); }
    }
    return 1;
}

/* Program census (ngl_prog_report): shaded fragments per fragment program and blend state over
 * every draw, to size what a fixed-function (MBX texenv) path could take. 48 keys. */
int ngl_mbx_rej_enabled;
unsigned long ngl_mbx_rej[16];
static const char *const mbx_rej_name[16] = {
    "nohook", "noctex", "nolin", "blend", "depth", "cmask", "wrap", "texsize",
    "target", "geom", "clip", "rect", "tri", "dup", "corner", "empty" };
typedef struct prog_key { const ngsl_shader *fs; uint64_t phash; int ncode, blend; unsigned bs, bd;
                          unsigned long long frags; unsigned draws; unsigned long mbx_rej[16]; } prog_key;
static prog_key g_pk[48]; static int g_npk; static unsigned long long g_pk_other;
static prog_key *g_pk_key;
static void prog_census_begin(ngl_ctx *C, const ngsl_shader *FS) {
    unsigned bs = C->en_blend ? C->blend_src[0] : 0, bd = C->en_blend ? C->blend_dst[0] : 0;
    prog_key *k = NULL;
    for (int i = 0; i < g_npk; i++) if ((FS->phash ? g_pk[i].phash == FS->phash : g_pk[i].fs == FS) && g_pk[i].blend == C->en_blend && g_pk[i].bs == bs && g_pk[i].bd == bd) { k = &g_pk[i]; break; }
    if (!k && g_npk < 48) { k = &g_pk[g_npk++]; k->fs = FS; k->phash = FS->phash; k->ncode = FS->ncode; k->blend = C->en_blend; k->bs = bs; k->bd = bd; }
    if (!k) { g_pk_cur = &g_pk_other; g_pk_key = NULL; return; }
    k->draws++; g_pk_cur = &k->frags; g_pk_key = k;
}
int ngl_prog_report(int i, char *b, int cap) {
    if (cap < 2) return 0;
    if (i == 0) for (int a = 1; a < g_npk; a++) for (int j = a; j > 0 && g_pk[j].frags > g_pk[j - 1].frags; j--) { prog_key t = g_pk[j]; g_pk[j] = g_pk[j - 1]; g_pk[j - 1] = t; }
    if (i >= g_npk) { if (i == g_npk && g_pk_other) { int n = rk_put(b, 0, cap, "other frags "); rk_num(b, n, cap, g_pk_other, 10); return 1; } return 0; }
    prog_key *k = &g_pk[i]; int n = 0;
    n = rk_put(b, n, cap, "frags "); n = rk_num(b, n, cap, k->frags, 10);
    n = rk_put(b, n, cap, " draws "); n = rk_num(b, n, cap, k->draws, 10);
    n = rk_put(b, n, cap, " fs "); n = rk_num(b, n, cap, k->phash, 16);
    n = rk_put(b, n, cap, " ncode "); n = rk_num(b, n, cap, (unsigned)k->ncode, 10);
    n = rk_put(b, n, cap, k->blend ? " blend " : " noblend"); if (k->blend) { n = rk_num(b, n, cap, k->bs, 16); n = rk_put(b, n, cap, "/"); n = rk_num(b, n, cap, k->bd, 16); }
    if (ngl_mbx_rej_enabled) {
        int any = 0;
        for (int r = 0; r < 16; r++) if (k->mbx_rej[r]) {
            n = rk_put(b, n, cap, any ? "," : " mbxrej ");
            n = rk_put(b, n, cap, mbx_rej_name[r]);
            n = rk_put(b, n, cap, ":");
            n = rk_num(b, n, cap, k->mbx_rej[r], 10);
            any = 1;
        }
    }
    return 1;
}

static void raster_tri(rstate *R, const vout *v0, const vout *v1, const vout *v2) {
    ngl_ctx *C = R->C;
    float x[3], y[3], z[3], iw[3];
    const vout *v[3] = { v0, v1, v2 };
    for (int i = 0; i < 3; i++) to_window(R, v[i]->clip, &x[i], &y[i], &z[i], &iw[i]);
    int64_t X[3], Y[3];
    for (int i = 0; i < 3; i++) {
        if (!(fabsf(x[i]) < 1048576.f) || !(fabsf(y[i]) < 1048576.f)) return;   /* guard band clipping keeps us far inside */
        X[i] = (int64_t)llroundf(x[i] * (1 << SUBPIX)); Y[i] = (int64_t)llroundf(y[i] * (1 << SUBPIX));
    }
    int64_t area2 = (X[1] - X[0]) * (Y[2] - Y[0]) - (X[2] - X[0]) * (Y[1] - Y[0]);
    if (area2 == 0) return;
    int ccw = area2 > 0;
    int front = C->front_face == GL_CCW ? ccw : !ccw;
    if (C->en_cull && (C->cull_mode == GL_FRONT_AND_BACK || (C->cull_mode == GL_FRONT && front) || (C->cull_mode == GL_BACK && !front))) return;
    C->st.triangles++;
    {   /* stats: two distinct x, two distinct y, same 1/w at every vertex */
        int dx = (X[0] != X[1]) + (X[0] != X[2]) + (X[1] != X[2]);
        int dy = (Y[0] != Y[1]) + (Y[0] != Y[2]) + (Y[1] != Y[2]);
        R->rect_tri = dx == 2 && dy == 2 && iw[0] == iw[1] && iw[1] == iw[2];
        if (R->rect_tri) rect_hist_note(R, X, Y, area2, v);
    }
    if (!ccw) {
        const vout *t = v[1]; v[1] = v[2]; v[2] = t; float f; int64_t q;
        f = x[1]; x[1] = x[2]; x[2] = f; f = y[1]; y[1] = y[2]; y[2] = f; f = z[1]; z[1] = z[2]; z[2] = f; f = iw[1]; iw[1] = iw[2]; iw[2] = f;
        q = X[1]; X[1] = X[2]; X[2] = q; q = Y[1]; Y[1] = Y[2]; Y[2] = q; area2 = -area2;
    }
    float farea = i64f(area2);
    float zoff = 0;
    if (C->en_poff) {
        /* max depth slope from the plane equation, plus units * minimum resolvable difference (2^-24) */
        float area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
        float dzdx = ((z[1] - z[0]) * (y[2] - y[0]) - (z[2] - z[0]) * (y[1] - y[0])) / area;
        float dzdy = ((x[1] - x[0]) * (z[2] - z[0]) - (x[2] - x[0]) * (z[1] - z[0])) / area;
        float m = fabsf(dzdx) > fabsf(dzdy) ? fabsf(dzdx) : fabsf(dzdy);
        zoff = m * C->poff_factor + C->poff_units * (1.f / 16777216.f);
    }
    int64_t mnx = X[0], mxx = X[0], mny = Y[0], mxy = Y[0];
    for (int i = 1; i < 3; i++) { if (X[i] < mnx) mnx = X[i]; if (X[i] > mxx) mxx = X[i]; if (Y[i] < mny) mny = Y[i]; if (Y[i] > mxy) mxy = Y[i]; }
    int bx0 = (int)(mnx >> SUBPIX), bx1 = (int)((mxx >> SUBPIX) + 1), by0 = (int)(mny >> SUBPIX), by1 = (int)((mxy >> SUBPIX) + 1);
    if (bx0 < R->x0) bx0 = R->x0; if (by0 < R->y0) by0 = R->y0;
    if (bx1 > R->x1) bx1 = R->x1; if (by1 > R->y1) by1 = R->y1;
    if (bx0 >= bx1 || by0 >= by1) return;
    /* edge i is opposite vertex i: from v[(i+1)%3] to v[(i+2)%3]; interior positive */
    int64_t A[3], B[3], E0[3]; int bias[3];
    const int64_t half = 1 << (SUBPIX - 1);
    for (int i = 0; i < 3; i++) {
        int a = (i + 1) % 3, b = (i + 2) % 3;
        A[i] = Y[a] - Y[b]; B[i] = X[b] - X[a];
        /* value at the centre of pixel (bx0, by0) */
        int64_t cx = ((int64_t)bx0 << SUBPIX) + half, cy = ((int64_t)by0 << SUBPIX) + half;
        E0[i] = A[i] * (cx - X[a]) + B[i] * (cy - Y[a]);
        /* top-left rule: a pixel centre exactly on a top or left edge is inside */
        int tl = (A[i] > 0) || (A[i] == 0 && B[i] < 0);
        bias[i] = tl ? 0 : -1;
    }
    prg *p = R->p;
    float *FR = R->FR;
    int64_t sA[3] = { A[0] * ((int64_t)1 << SUBPIX), A[1] * ((int64_t)1 << SUBPIX), A[2] * ((int64_t)1 << SUBPIX) };
    for (int py = by0; py < by1; py++) {
        int64_t er[3];
        for (int i = 0; i < 3; i++) er[i] = E0[i] + B[i] * ((int64_t)(py - by0) << SUBPIX);
        /* edge values step by A << SUBPIX per pixel: integer adds, same values as
         * the per-pixel multiply (P4/CPU: ARMv7 has no 64-bit multiply instruction) */
        int64_t e0 = er[0] - sA[0], e1 = er[1] - sA[1], e2 = er[2] - sA[2];
        for (int px = bx0; px < bx1; px++) {
            e0 += sA[0]; e1 += sA[1]; e2 += sA[2];
            if (e0 + bias[0] < 0 || e1 + bias[1] < 0 || e2 + bias[2] < 0) continue;
            float l0 = i64f(e0) / farea, l1 = i64f(e1) / farea, l2 = i64f(e2) / farea;
            float pw0 = l0 * iw[0], pw1 = l1 * iw[1], pw2 = l2 * iw[2];
            float sw = pw0 + pw1 + pw2;
            float q0 = pw0 / sw, q1 = pw1 / sw, q2 = pw2 / sw;
            float zz = l0 * z[0] + l1 * z[1] + l2 * z[2] + zoff;
            int vo = 0;
            for (int m = 0; m < p->nvm; m++) {
                float *dst = FR + p->vm[m].fs;
                for (int k = 0; k < p->vm[m].n; k++, vo++) dst[k] = q0 * v[0]->var[vo] + q1 * v[1]->var[vo] + q2 * v[2]->var[vo];
            }
            fragment(R, px, py, zz, sw, front, NULL);
        }
    }
}

static void raster_line(rstate *R, const vout *a, const vout *b) {
    float x0, y0, z0, w0, x1, y1, z1, w1;
    to_window(R, a->clip, &x0, &y0, &z0, &w0);
    to_window(R, b->clip, &x1, &y1, &z1, &w1);
    float dx = x1 - x0, dy = y1 - y0;
    int steps = (int)(fabsf(dx) > fabsf(dy) ? fabsf(dx) : fabsf(dy));
    if (steps < 1) steps = 1;
    prg *p = R->p; float *FR = R->FR;
    for (int i = 0; i < steps; i++) {
        float t = (i + 0.5f) / steps;
        int px = (int)floorf(x0 + dx * t), py = (int)floorf(y0 + dy * t);
        if (px < R->x0 || py < R->y0 || px >= R->x1 || py >= R->y1) continue;
        float pa = (1 - t) * w0, pb = t * w1, s = pa + pb;
        float qa = pa / s, qb = pb / s;
        int vo = 0;
        for (int m = 0; m < p->nvm; m++) {
            float *dst = FR + p->vm[m].fs;
            for (int k = 0; k < p->vm[m].n; k++, vo++) dst[k] = qa * a->var[vo] + qb * b->var[vo];
        }
        fragment(R, px, py, z0 + (z1 - z0) * t, s, 1, NULL);
    }
}

static void raster_point(rstate *R, const vout *a) {
    float x, y, z, iw;
    to_window(R, a->clip, &x, &y, &z, &iw);
    float ps = a->psize < 1 ? 1 : a->psize > 64 ? 64 : a->psize;
    int px0 = (int)floorf(x - ps / 2 + 0.5f), py0 = (int)floorf(y - ps / 2 + 0.5f), n = (int)(ps + 0.5f);
    prg *p = R->p; float *FR = R->FR;
    int vo = 0;
    for (int m = 0; m < p->nvm; m++) { float *dst = FR + p->vm[m].fs; for (int k = 0; k < p->vm[m].n; k++, vo++) dst[k] = a->var[vo]; }
    for (int j = 0; j < n; j++) for (int i = 0; i < n; i++) {
        int px = px0 + i, py = py0 + j;
        if (px < R->x0 || py < R->y0 || px >= R->x1 || py >= R->y1) continue;
        float pc[2] = { (px + 0.5f - (x - ps / 2)) / ps, 1.f - (py + 0.5f - (y - ps / 2)) / ps };
        fragment(R, px, py, z, iw, 1, pc);
    }
}

/* Homogeneous clipping: always against the near/far planes (-w <= z <= w) and
 * against a guard band |x|,|y| <= GUARD*w, so window coordinates stay small
 * enough for exact fixed-point edge functions. */
#define GUARD 16.f
static float plane_dist(const float *c, int plane) {
    switch (plane) {
    case 0: return c[3] + c[2]; case 1: return c[3] - c[2];
    case 2: return GUARD * c[3] + c[0]; case 3: return GUARD * c[3] - c[0];
    case 4: return GUARD * c[3] + c[1]; default: return GUARD * c[3] - c[1];
    }
}
static int clip_poly(vout *in, int n, vout *out, int nvary, float *pool, int *poolused, int plane) {
    int m = 0;
    for (int i = 0; i < n; i++) {
        vout *a = &in[i], *b = &in[(i + 1) % n];
        float da = plane_dist(a->clip, plane), db = plane_dist(b->clip, plane);
        if (da >= 0) out[m++] = *a;
        if ((da >= 0) != (db >= 0)) {
            float t = da / (da - db);
            vout *o = &out[m++];
            for (int k = 0; k < 4; k++) o->clip[k] = a->clip[k] + t * (b->clip[k] - a->clip[k]);
            o->psize = a->psize;
            o->var = pool + *poolused; *poolused += nvary;
            for (int k = 0; k < nvary; k++) o->var[k] = a->var[k] + t * (b->var[k] - a->var[k]);
        }
    }
    return m;
}
#define MAXVARY 64
static void draw_tri(rstate *R, const vout *a, const vout *b, const vout *c) {
    const vout *v[3] = { a, b, c };
    unsigned outside = 0;
    for (int i = 0; i < 3; i++) for (int pl = 0; pl < 6; pl++) if (!(plane_dist(v[i]->clip, pl) >= 0)) outside |= 1u << pl;
    if (!outside) { raster_tri(R, a, b, c); return; }
    /* each plane adds at most one vertex: 3 + 6 = 9 */
    float pool[12 * 6 * MAXVARY];
    int used = 0;
    vout p0[12], p1[12];
    p0[0] = *a; p0[1] = *b; p0[2] = *c;
    int nvary = R->nvary > MAXVARY ? MAXVARY : R->nvary;
    if (R->nvary > MAXVARY) ngl_logf_once("clipvary", "[NGL] too many varying floats for clipping; extra varyings not interpolated at clip edges");
    int n = 3;
    vout *src = p0, *dst = p1;
    for (int pl = 0; pl < 6 && n >= 3; pl++) {
        if (!(outside & (1u << pl))) continue;
        n = clip_poly(src, n, dst, nvary, pool, &used, pl);
        vout *t = src; src = dst; dst = t;
    }
    for (int i = 1; i + 1 < n; i++) raster_tri(R, &src[0], &src[i], &src[i + 1]);
}


/* ------------------------------------------------------------ MBX offload (MBX-PLAN M2b) */
int (*ngl_mbx_draw)(const ngl_mbx_quad *q, int copy);
void (*ngl_mbx_compare)(const ngl_mbx_quad *q, int ring_changed);
int ngl_mbx_check;
unsigned long ngl_mbx_stats[4];

static void mbx_note_rej(int why)
{
    ngl_mbx_rej[why]++;
    if (g_pk_key) g_pk_key->mbx_rej[why]++;
}

int ngl_mbx_rej_report(char *b, int cap)
{
    if (cap < 2) return 0;
    int n = 0;
    n = rk_put(b, n, cap, "offered "); n = rk_num(b, n, cap, ngl_mbx_stats[0], 10);
    n = rk_put(b, n, cap, " drawn "); n = rk_num(b, n, cap, ngl_mbx_stats[1], 10);
    n = rk_put(b, n, cap, " hookrej "); n = rk_num(b, n, cap, ngl_mbx_stats[2], 10);
    n = rk_put(b, n, cap, " compared "); n = rk_num(b, n, cap, ngl_mbx_stats[3], 10);
    for (int r = 0; r < 16; r++) if (ngl_mbx_rej[r]) {
        n = rk_put(b, n, cap, " | "); n = rk_put(b, n, cap, mbx_rej_name[r]);
        n = rk_put(b, n, cap, " "); n = rk_num(b, n, cap, ngl_mbx_rej[r], 10);
    }
    return 1;
}
static uint8_t mbx_u8(float c) { return (uint8_t)(c <= 0.f ? 0 : c >= 1.f ? 255 : (int)(c * 255.f + 0.5f)); }
/* 1-pixel ring around [x0,x1) x [y0,y1), clipped to the draw's clip rect; returns its length */
static int mbx_ring(const rstate *R, const ngl_mbx_quad *q, uint32_t *out, int cap) {
    int n = 0;
    for (int y = q->cy0 - 1; y <= q->cy1; y++)
        for (int x = q->cx0 - 1; x <= q->cx1; x++) {
            if (y >= q->cy0 && y < q->cy1 && x >= q->cx0 && x < q->cx1) continue;
            if (x < R->x0 || y < R->y0 || x >= R->x1 || y >= R->y1) continue;
            if (n < cap) memcpy(&out[n], q->dst + ((long)y * q->dstride + x) * 4, 4);
            n++;
        }
    return n;
}
/* 1: the draw was done by MBX (skip the CPU); 0: rasterize on the CPU (*chk set: compare after) */
static int mbx_try(rstate *R, const vout *verts, int count, unsigned mode, ngl_mbx_quad *q) {
    ngl_ctx *C = R->C;
#define MBX_REJ(code) do { if (ngl_mbx_rej_enabled) mbx_note_rej(code); return 0; } while (0)
    if (!ngl_mbx_draw) MBX_REJ(0);
    if (!R->ctex || !R->ct) MBX_REJ(1);
    if (!R->clin) MBX_REJ(2);
    if (C->en_blend) MBX_REJ(3);
    if (C->en_depth || C->en_stencil) MBX_REJ(4);
    if (!C->cmask[0] || !C->cmask[1] || !C->cmask[2] || !C->cmask[3]) MBX_REJ(5);
    const tex *t = R->ct;
    if (t->wrap_s != GL_CLAMP_TO_EDGE || t->wrap_t != GL_CLAMP_TO_EDGE || !t->img[0][0]) MBX_REJ(6);
    if (t->w[0][0] < 1 || t->h[0][0] < 1 || t->w[0][0] > 1024 || t->h[0][0] > 1024) MBX_REJ(7);
    if (!R->T.color || R->T.cw < R->T.w) MBX_REJ(8);
    if (!((mode == GL_TRIANGLE_STRIP || mode == GL_TRIANGLE_FAN) && count == 4) && !(mode == GL_TRIANGLES && count == 6)) MBX_REJ(9);
    /* window positions; one 1/w; two distinct x and two distinct y */
    float wx[6], wy[6], wz, iw[6];
    for (int i = 0; i < count; i++) {
        if (!(verts[i].clip[3] > 0.f)) MBX_REJ(10);
        for (int pl = 0; pl < 6; pl++) if (!(plane_dist(verts[i].clip, pl) >= 0)) MBX_REJ(10);
        to_window(R, verts[i].clip, &wx[i], &wy[i], &wz, &iw[i]);
        if (iw[i] != iw[0]) MBX_REJ(10);
    }
    float xa = wx[0], xb = wx[0], ya = wy[0], yb = wy[0];
    for (int i = 1; i < count; i++) { if (wx[i] < xa) xa = wx[i]; if (wx[i] > xb) xb = wx[i]; if (wy[i] < ya) ya = wy[i]; if (wy[i] > yb) yb = wy[i]; }
    if (!(xa < xb && ya < yb)) MBX_REJ(11);
    int corner[6], seen[4] = { -1, -1, -1, -1 };
    for (int i = 0; i < count; i++) {
        int cx = wx[i] == xa ? 0 : wx[i] == xb ? 1 : -1, cy = wy[i] == ya ? 0 : wy[i] == yb ? 2 : -1;
        if (cx < 0 || cy < 0) MBX_REJ(11);
        corner[i] = cx + cy;
    }
    /* the triangles: each has three distinct corners and the two missing corners are opposite */
    int tri[2][3], nt = 2;
    if (mode == GL_TRIANGLES) { for (int k = 0; k < 3; k++) { tri[0][k] = k; tri[1][k] = 3 + k; } }
    else if (mode == GL_TRIANGLE_STRIP) { tri[0][0] = 0; tri[0][1] = 1; tri[0][2] = 2; tri[1][0] = 1; tri[1][1] = 2; tri[1][2] = 3; }
    else { tri[0][0] = 0; tri[0][1] = 1; tri[0][2] = 2; tri[1][0] = 0; tri[1][1] = 2; tri[1][2] = 3; }
    int miss[2];
    for (int k = 0; k < nt; k++) {
        int m = 0;
        for (int j = 0; j < 3; j++) m |= 1 << corner[tri[k][j]];
        if (m != 0xe && m != 0xd && m != 0xb && m != 0x7) MBX_REJ(12);
        miss[k] = m == 0xe ? 0 : m == 0xd ? 1 : m == 0xb ? 2 : 3;
    }
    if ((miss[0] ^ miss[1]) != 3) MBX_REJ(12);
    /* per corner: uv and colour; duplicates must agree (the quad is affine in them) */
    int other = R->cm.a == R->cm.tex ? R->cm.b : R->cm.a;
    float *FR = R->FR;
    const prg *p = R->p;
    for (int i = 0; i < count; i++) {
        int vo = 0;
        for (int m = 0; m < p->nvm; m++) { memcpy(FR + p->vm[m].fs, verts[i].var + vo, sizeof(float) * (size_t)p->vm[m].n); vo += p->vm[m].n; }
        float u = FR[R->cm.uv], v = FR[R->cm.uv + 1];
        uint8_t c[4] = { mbx_u8(FR[other]), mbx_u8(FR[other + 1]), mbx_u8(FR[other + 2]), mbx_u8(FR[other + 3]) };
        int k = corner[i];
        if (seen[k] < 0) { seen[k] = i; q->u[k] = u; q->v[k] = v; memcpy(q->col[k], c, 4); }
        else if (q->u[k] != u || q->v[k] != v || memcmp(q->col[k], c, 4)) MBX_REJ(13);
    }
    for (int k = 0; k < 4; k++) if (seen[k] < 0) MBX_REJ(14);
    q->uv01 = 1;
    for (int k = 0; k < 4; k++) if (!(q->u[k] >= 0.f && q->u[k] <= 1.f && q->v[k] >= 0.f && q->v[k] <= 1.f)) q->uv01 = 0;
    q->cpu_us = 0;
    q->tex = t->img[0][0]; q->tw = t->w[0][0]; q->th = t->h[0][0]; q->tex_gen = t->gen;
    q->x0 = xa; q->y0 = ya; q->x1 = xb; q->y1 = yb;
    q->dst = R->T.color; q->dw = R->T.w; q->dh = R->T.h; q->dstride = R->T.cw;
    /* covered pixels: centre inside [xa,xb) x [ya,yb), clipped to viewport, target and scissor */
    q->cx0 = (int)ceilf(xa - 0.5f); q->cx1 = (int)ceilf(xb - 0.5f);
    q->cy0 = (int)ceilf(ya - 0.5f); q->cy1 = (int)ceilf(yb - 0.5f);
    if (q->cx0 < R->x0) q->cx0 = R->x0; if (q->cy0 < R->y0) q->cy0 = R->y0;
    if (q->cx1 > R->x1) q->cx1 = R->x1; if (q->cy1 > R->y1) q->cy1 = R->y1;
    if (q->cx0 >= q->cx1 || q->cy0 >= q->cy1) MBX_REJ(15);
    ngl_mbx_stats[0]++;
    return 1;
#undef MBX_REJ
}

static void do_draw(unsigned mode, int count, unsigned itype, const void *indices, int first) {
    CTXV
    if (mode > GL_TRIANGLE_FAN) { seterr(C, GL_INVALID_ENUM); return; }
    if (count < 0) { seterr(C, GL_INVALID_VALUE); return; }
    prg *p = get_program(C, C->program);
    if (!p || !p->linked) { ngl_logf_once("noprog", "[NGL] draw without a linked program (no fixed function in ES2)"); return; }
    rstate R; memset(&R, 0, sizeof R);
    if (resolve_fb(C, &R.T) != GL_FRAMEBUFFER_COMPLETE) { seterr(C, GL_INVALID_FRAMEBUFFER_OPERATION); return; }
    if (!materialize(&R.T, C->en_depth, C->en_stencil)) { seterr(C, GL_OUT_OF_MEMORY); return; }
    if (count == 0) return;
    C->st.draws++;
    vao *va = cur_vao(C);
    /* index list */
    const uint8_t *ip = NULL; buf *eb = NULL;
    if (indices || itype) {
        if (itype != GL_UNSIGNED_BYTE && itype != GL_UNSIGNED_SHORT && itype != GL_UNSIGNED_INT) { seterr(C, GL_INVALID_ENUM); return; }
        int isz = itype == GL_UNSIGNED_BYTE ? 1 : itype == GL_UNSIGNED_SHORT ? 2 : 4;
        if (va->ebo) {
            eb = buf_obj(C, va->ebo, 0);
            if (!eb || !eb->data || (long)(uintptr_t)indices + (long)count * isz > eb->size) { seterr(C, GL_INVALID_OPERATION); ngl_logf_once("ebo-oob", "[NGL] glDrawElements reads past the element buffer"); return; }
            ip = eb->data + (uintptr_t)indices;
        } else ip = (const uint8_t *)indices;
        if (!ip) { seterr(C, GL_INVALID_OPERATION); return; }
    }
    ngsl_shader *VS = p->lvs->s, *FS = p->lfs->s;
    float *VR = (float *)malloc(sizeof(float) * (size_t)VS->nregs);
    float *FR = (float *)malloc(sizeof(float) * (size_t)FS->nregs);
    int nv = p->nvary;
    vout *verts = (vout *)malloc(sizeof(vout) * (size_t)count);
    float *vars = (float *)malloc(sizeof(float) * (size_t)(nv ? nv : 1) * (size_t)count);
    if (!VR || !FR || !verts || !vars) { free(VR); free(FR); free(verts); free(vars); seterr(C, GL_OUT_OF_MEMORY); return; }
    memcpy(VR, VS->init, sizeof(float) * (size_t)VS->nregs);
    memcpy(FR, FS->init, sizeof(float) * (size_t)FS->nregs);
    for (int i = 0; i < p->nu; i++) {
        uent *u = &p->u[i];
        int n = u->esize * u->count;
        if (u->voff[0] >= 0) memcpy(VR + u->voff[0], p->uvals + u->store, sizeof(float) * (size_t)n);
        if (u->voff[1] >= 0) memcpy(FR + u->voff[1], p->uvals + u->store, sizeof(float) * (size_t)n);
    }
    draw_env E; memset(&E, 0, sizeof E);
    E.C = C; E.p = p;
    for (int u = 0; u < MAX_UNITS; u++) for (int k = 0; k < 2; k++) { E.units[u][k] = tex_obj(C, C->bound_tex[u][k]); E.complete[u][k] = tex_complete(E.units[u][k]); }
    ngsl_env env = { &E, sampler_cb };
    /* vertex stage, one invocation per element (indexed draws re-run shared indices: correct, simple) */
    int ok = 1;
    for (int i = 0; i < count && ok; i++) {
        unsigned idx;
        if (ip) idx = itype == GL_UNSIGNED_BYTE ? ip[i] : itype == GL_UNSIGNED_SHORT ? ((const uint16_t *)(const void *)ip)[i] : ((const uint32_t *)(const void *)ip)[i];
        else idx = (unsigned)(first + i);
        for (int a = 0; a < p->na; a++) {
            aent *ae = &p->a[a];
            for (int l = 0; l < ae->nloc; l++) {
                float val[4];
                if (!fetch_attr(C, &va->at[ae->loc + l], idx, ae->loc + l, val)) { ok = 0; break; }
                int comps = ae->nloc > 1 ? ae->esize / ae->nloc : ae->esize;
                memcpy(VR + ae->vsoff + l * comps, val, sizeof(float) * (size_t)comps);
            }
            if (!ok) break;
        }
        if (!ok) { seterr(C, GL_INVALID_OPERATION); ngl_logf_once("vfetch", "[NGL] vertex fetch out of bounds or from a deleted buffer"); break; }
        g_pf.vs_exec++;
        if (ngsl_exec(VS, VR, &env) < 0) { ngl_logf_once("vsfault", "[NGL] vertex shader VM fault"); ok = 0; break; }
        vout *o = &verts[i];
        memcpy(o->clip, VR + VS->pos_off, sizeof o->clip);
        o->psize = VR[VS->psize_off];
        o->var = vars + (size_t)i * (nv ? nv : 1);
        int vo = 0;
        for (int m = 0; m < p->nvm; m++) { memcpy(o->var + vo, VR + p->vm[m].vs, sizeof(float) * (size_t)p->vm[m].n); vo += p->vm[m].n; }
    }
    if (ok) {
#ifdef NB05_PROF
        g_nbp_fs = nbp_get(FS->phash);
#endif
        prog_census_begin(C, FS);
        R.ctex = 0;
        if (!ngl_ctex_disable && ngsl_match_ctex(FS, &R.cm)) {
            int u = (int)FR[R.cm.unit];
            R.ct = NULL; R.clin = 0;
            if (u >= 0 && u < MAX_UNITS && E.units[u][0] && E.complete[u][0]) { R.ct = E.units[u][0]; R.clin = R.ct->mag_f == GL_LINEAR; }
            R.ctex = 1;
        }
        R.C = C; R.p = p; R.FS = FS; R.FR = FR; R.env = env; R.E = &E; R.nvary = nv;
        R.blendfast = !ngl_blendfast_disable && C->en_blend &&
            C->blend_src[0] == GL_ONE && C->blend_src[1] == GL_ONE &&
            C->blend_dst[0] == GL_ONE_MINUS_SRC_ALPHA && C->blend_dst[1] == GL_ONE_MINUS_SRC_ALPHA &&
            C->blend_eq[0] == GL_FUNC_ADD && C->blend_eq[1] == GL_FUNC_ADD &&
            C->cmask[0] && C->cmask[1] && C->cmask[2] && C->cmask[3];
        R.x0 = C->vp[0]; R.y0 = C->vp[1]; R.x1 = C->vp[0] + C->vp[2]; R.y1 = C->vp[1] + C->vp[3];
        intersect(&R.x0, &R.y0, &R.x1, &R.y1, 0, 0, R.T.w, R.T.h);
        if (C->en_scissor) intersect(&R.x0, &R.y0, &R.x1, &R.y1, C->sc[0], C->sc[1], C->sc[2], C->sc[3]);
        ngl_mbx_quad mq; int mchk = 0;
        static uint32_t mring[4 * 1100];
        int nring = 0;
        if (R.x0 < R.x1 && R.y0 < R.y1 && mbx_try(&R, verts, count, mode, &mq)) {
            if (ngl_mbx_check > 0) {
                if (ngl_mbx_draw(&mq, 0)) { mchk = 1; ngl_mbx_check--; nring = mbx_ring(&R, &mq, mring, (int)(sizeof mring / sizeof mring[0])); }
                else ngl_mbx_stats[2]++;
            } else if (ngl_mbx_draw(&mq, 1)) { ngl_mbx_stats[1]++; R.x1 = R.x0; }   /* drawn: skip the CPU raster */
            else ngl_mbx_stats[2]++;
        }
        unsigned mt0 = mchk ? pf_now() : 0;
        if (R.x0 < R.x1 && R.y0 < R.y1) {
            switch (mode) {
            case GL_TRIANGLES: for (int i = 0; i + 2 < count; i += 3) draw_tri(&R, &verts[i], &verts[i + 1], &verts[i + 2]); break;
            case GL_TRIANGLE_STRIP:
                for (int i = 0; i + 2 < count; i++) {
                    if (i & 1) draw_tri(&R, &verts[i + 1], &verts[i], &verts[i + 2]);
                    else draw_tri(&R, &verts[i], &verts[i + 1], &verts[i + 2]);
                }
                break;
            case GL_TRIANGLE_FAN: for (int i = 1; i + 1 < count; i++) draw_tri(&R, &verts[0], &verts[i], &verts[i + 1]); break;
            case GL_LINES: for (int i = 0; i + 1 < count; i += 2) raster_line(&R, &verts[i], &verts[i + 1]); break;
            case GL_LINE_STRIP: for (int i = 0; i + 1 < count; i++) raster_line(&R, &verts[i], &verts[i + 1]); break;
            case GL_LINE_LOOP: for (int i = 0; i < count && count > 1; i++) raster_line(&R, &verts[i], &verts[(i + 1) % count]); break;
            case GL_POINTS: for (int i = 0; i < count; i++) if (verts[i].clip[3] > 0) raster_point(&R, &verts[i]); break;
            }
        }
        if (mchk) {
            static uint32_t after[4 * 1100];
            int na = mbx_ring(&R, &mq, after, (int)(sizeof after / sizeof after[0])), changed = 0;
            for (int i = 0; i < na && i < nring && i < (int)(sizeof after / sizeof after[0]); i++) changed += after[i] != mring[i];
            ngl_mbx_stats[3]++;
            mq.cpu_us = pf_us(mt0);
            if (ngl_mbx_compare) ngl_mbx_compare(&mq, changed);
        }
    }
    free(VR); free(FR); free(verts); free(vars);
}
void ngl_glDrawArrays(unsigned mode, int first, int count) {
    CTXV if (first < 0) { seterr(C, GL_INVALID_VALUE); return; }
    unsigned t0 = pf_now(); g_pf.draws++;
#ifdef NB05_PROF
    g_nbp_fs = NULL;
#endif
    do_draw(mode, count, 0, NULL, first);
#ifdef NB05_PROF
    if (g_nbp_fs) { g_nbp_fs->draws++; g_nbp_fs->dus += pf_us(t0); }
#endif
    g_pf.draw_us += pf_us(t0);
}
void ngl_glDrawElements(unsigned mode, int count, unsigned type, const void *indices) {
    CTXV (void)C;
    if (!type) type = 0xffffffffu;
    unsigned t0 = pf_now(); g_pf.draws++;
#ifdef NB05_PROF
    g_nbp_fs = NULL;
#endif
    do_draw(mode, count, type, indices ? indices : (const void *)0, 0);
#ifdef NB05_PROF
    if (g_nbp_fs) { g_nbp_fs->draws++; g_nbp_fs->dus += pf_us(t0); }
#endif
    g_pf.draw_us += pf_us(t0);
}

/* ---------------------------------------------------------------- queries */
const unsigned char *ngl_glGetString(unsigned name) {
    CTX(NULL)
    switch (name) {
    case GL_VENDOR: return (const unsigned char *)"NanoGLES";
    case GL_RENDERER: return (const unsigned char *)"NanoGLES Software Rasterizer";
    case GL_VERSION: return (const unsigned char *)"OpenGL ES 2.0 NanoGLES-0.2";
    case GL_SHADING_LANGUAGE_VERSION: return (const unsigned char *)"OpenGL ES GLSL ES 1.00";
    case GL_EXTENSIONS:
        return (const unsigned char *)"GL_OES_rgb8_rgba8 GL_OES_depth24 GL_OES_packed_depth_stencil GL_OES_mapbuffer "
               "GL_EXT_map_buffer_range GL_EXT_discard_framebuffer GL_APPLE_sync GL_EXT_texture_format_BGRA8888 "
               "GL_APPLE_texture_format_BGRA8888 GL_OES_vertex_array_object GL_OES_element_index_uint "
               "GL_EXT_blend_minmax GL_EXT_debug_label GL_EXT_debug_marker";
    }
    seterr(C, GL_INVALID_ENUM);
    return NULL;
}
/* returns number of values written; kind 0 int, 1 float, 2 bool */
static int get_param(ngl_ctx *C, unsigned pname, float *f) {
    switch (pname) {
    case GL_VIEWPORT: for (int i = 0; i < 4; i++) f[i] = (float)C->vp[i]; return 4;
    case GL_SCISSOR_BOX: for (int i = 0; i < 4; i++) f[i] = (float)C->sc[i]; return 4;
    case GL_COLOR_CLEAR_VALUE: for (int i = 0; i < 4; i++) f[i] = C->clear_c[i]; return 4;
    case GL_BLEND_COLOR_VALUE: for (int i = 0; i < 4; i++) f[i] = C->blend_c[i]; return 4;
    case GL_COLOR_WRITEMASK: for (int i = 0; i < 4; i++) f[i] = (float)C->cmask[i]; return 4;
    case GL_DEPTH_RANGE: f[0] = C->dr[0]; f[1] = C->dr[1]; return 2;
    case GL_ALIASED_POINT_SIZE_RANGE: f[0] = 1; f[1] = 64; return 2;
    case GL_ALIASED_LINE_WIDTH_RANGE: f[0] = 1; f[1] = 1; return 2;
    case GL_MAX_VIEWPORT_DIMS: f[0] = f[1] = 4096; return 2;
    case GL_DEPTH_CLEAR_VALUE: f[0] = C->clear_d; return 1;
    case GL_LINE_WIDTH: f[0] = C->line_width; return 1;
    case GL_POLYGON_OFFSET_FACTOR: f[0] = C->poff_factor; return 1;
    case GL_POLYGON_OFFSET_UNITS: f[0] = C->poff_units; return 1;
    case GL_SAMPLE_COVERAGE_VALUE: f[0] = 1; return 1;
    case GL_SAMPLE_COVERAGE_INVERT: f[0] = 0; return 1;
    }
    int v;
    switch (pname) {
    case GL_ARRAY_BUFFER_BINDING: v = (int)C->array_buffer; break;
    case GL_ELEMENT_ARRAY_BUFFER_BINDING: v = (int)cur_vao(C)->ebo; break;
    case GL_VERTEX_ARRAY_BINDING_OES: v = (int)C->cur_vao; break;
    case GL_CURRENT_PROGRAM: v = (int)C->program; break;
    case GL_FRAMEBUFFER_BINDING: v = (int)C->fbo; break;
    case GL_RENDERBUFFER_BINDING: v = (int)C->rbo; break;
    case GL_TEXTURE_BINDING_2D: v = (int)C->bound_tex[C->active_unit][0]; break;
    case GL_TEXTURE_BINDING_CUBE_MAP: v = (int)C->bound_tex[C->active_unit][1]; break;
    case GL_ACTIVE_TEXTURE: v = (int)(GL_TEXTURE0 + C->active_unit); break;
    case GL_BLEND: v = C->en_blend; break; case GL_DEPTH_TEST: v = C->en_depth; break; case GL_STENCIL_TEST: v = C->en_stencil; break;
    case GL_SCISSOR_TEST: v = C->en_scissor; break; case GL_CULL_FACE: v = C->en_cull; break; case GL_DITHER: v = C->en_dither; break;
    case GL_POLYGON_OFFSET_FILL: v = C->en_poff; break; case GL_SAMPLE_ALPHA_TO_COVERAGE: v = C->en_satc; break; case GL_SAMPLE_COVERAGE: v = C->en_sc; break;
    case GL_BLEND_SRC_RGB: v = (int)C->blend_src[0]; break; case GL_BLEND_DST_RGB: v = (int)C->blend_dst[0]; break;
    case GL_BLEND_SRC_ALPHA: v = (int)C->blend_src[1]; break; case GL_BLEND_DST_ALPHA: v = (int)C->blend_dst[1]; break;
    case GL_BLEND_EQUATION_RGB: v = (int)C->blend_eq[0]; break; case GL_BLEND_EQUATION_ALPHA: v = (int)C->blend_eq[1]; break;
    case GL_DEPTH_FUNC: v = (int)C->depth_func; break; case GL_DEPTH_WRITEMASK: v = C->depth_mask; break;
    case GL_STENCIL_FUNC: v = (int)C->st_func[0]; break; case GL_STENCIL_REF: v = C->st_ref[0]; break;
    case GL_STENCIL_VALUE_MASK: v = (int)C->st_vmask[0]; break; case GL_STENCIL_WRITEMASK: v = (int)C->st_wmask[0]; break;
    case GL_STENCIL_FAIL: v = (int)C->st_fail[0]; break; case GL_STENCIL_PASS_DEPTH_FAIL: v = (int)C->st_zfail[0]; break;
    case GL_STENCIL_PASS_DEPTH_PASS: v = (int)C->st_zpass[0]; break;
    case GL_STENCIL_BACK_FUNC: v = (int)C->st_func[1]; break; case GL_STENCIL_BACK_REF: v = C->st_ref[1]; break;
    case GL_STENCIL_BACK_VALUE_MASK: v = (int)C->st_vmask[1]; break; case GL_STENCIL_BACK_WRITEMASK: v = (int)C->st_wmask[1]; break;
    case GL_STENCIL_BACK_FAIL: v = (int)C->st_fail[1]; break; case GL_STENCIL_BACK_PASS_DEPTH_FAIL: v = (int)C->st_zfail[1]; break;
    case GL_STENCIL_BACK_PASS_DEPTH_PASS: v = (int)C->st_zpass[1]; break;
    case GL_STENCIL_CLEAR_VALUE: v = C->clear_s; break;
    case GL_CULL_FACE_MODE: v = (int)C->cull_mode; break; case GL_FRONT_FACE: v = (int)C->front_face; break;
    case GL_UNPACK_ALIGNMENT: v = C->unpack_align; break; case GL_PACK_ALIGNMENT: v = C->pack_align; break;
    case GL_GENERATE_MIPMAP_HINT: v = (int)C->hint_mipmap; break;
    case GL_MAX_TEXTURE_SIZE: case GL_MAX_CUBE_MAP_TEXTURE_SIZE: case GL_MAX_RENDERBUFFER_SIZE: v = 4096; break;
    case GL_MAX_VERTEX_ATTRIBS: v = MAX_ATTRIBS; break;
    case GL_MAX_VERTEX_UNIFORM_VECTORS: v = 128; break;
    case GL_MAX_FRAGMENT_UNIFORM_VECTORS: v = 64; break;
    case GL_MAX_VARYING_VECTORS: v = 8; break;
    case GL_MAX_TEXTURE_IMAGE_UNITS: case GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS: case GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS: v = MAX_UNITS; break;
    case GL_SUBPIXEL_BITS: v = SUBPIX; break;
    case GL_RED_BITS: case GL_GREEN_BITS: case GL_BLUE_BITS: case GL_ALPHA_BITS: case GL_DEPTH_BITS: case GL_STENCIL_BITS: {
        rtarget T; v = 0;
        if (resolve_fb(C, &T) == GL_FRAMEBUFFER_COMPLETE) {
            if (pname == GL_DEPTH_BITS) v = T.drb ? 24 : 0;
            else if (pname == GL_STENCIL_BITS) v = T.srb ? 8 : 0;
            else v = T.color ? 8 : 0;
        }
        break;
    }
    case GL_IMPLEMENTATION_COLOR_READ_FORMAT: v = GL_BGRA_EXT; break;   /* what Apple's GLES2 reports (measured) */
    case GL_IMPLEMENTATION_COLOR_READ_TYPE: v = GL_UNSIGNED_BYTE; break;
    case GL_NUM_COMPRESSED_TEXTURE_FORMATS: case GL_NUM_SHADER_BINARY_FORMATS: v = 0; break;
    case GL_COMPRESSED_TEXTURE_FORMATS: return 0;
    case GL_SHADER_COMPILER: v = 1; break;
    case GL_SAMPLE_BUFFERS: v = 0; break; case GL_SAMPLES: v = 0; break;
    case GL_MAX_SAMPLES_APPLE: v = 1; break;
    default: return -1;
    }
    f[0] = (float)v;
    return 1;
}
/* names referenced above that the shorter define list lacked */
void ngl_glGetIntegerv(unsigned pname, int *out) {
    CTXV float f[4]; int n = get_param(C, pname, f);
    if (n < 0) { ngl_logf_once("getparam", "[NGL] glGet with an unknown pname (INVALID_ENUM)"); seterr(C, GL_INVALID_ENUM); return; }
    for (int i = 0; i < n; i++) {
        float v = f[i];
        if (pname == GL_COLOR_CLEAR_VALUE || pname == GL_BLEND_COLOR_VALUE || pname == GL_DEPTH_RANGE || pname == GL_DEPTH_CLEAR_VALUE) {
            double d = (double)v * 2147483647.0; out[i] = (int)(d >= 0 ? d + 0.5 : d - 0.5);
        } else out[i] = (int)(v >= 0 ? v + 0.5f : v - 0.5f);
    }
}
void ngl_glGetFloatv(unsigned pname, float *out) {
    CTXV float f[4]; int n = get_param(C, pname, f);
    if (n < 0) { ngl_logf_once("getparam", "[NGL] glGet with an unknown pname (INVALID_ENUM)"); seterr(C, GL_INVALID_ENUM); return; }
    for (int i = 0; i < n; i++) out[i] = f[i];
}
void ngl_glGetBooleanv(unsigned pname, unsigned char *out) {
    CTXV float f[4]; int n = get_param(C, pname, f);
    if (n < 0) { ngl_logf_once("getparam", "[NGL] glGet with an unknown pname (INVALID_ENUM)"); seterr(C, GL_INVALID_ENUM); return; }
    for (int i = 0; i < n; i++) out[i] = f[i] != 0;
}
