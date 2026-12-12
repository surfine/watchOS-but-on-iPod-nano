/* mbxhost.c - MBX-PLAN M1: run the emulator's MBX Lite software renderer
 * (third_party/NanoEmu/.../nano7_mbxr.c, built unmodified against the stubs in
 * stub/) and NanoGLES' CPU renderer (sw/ngl.c) on the same textured quad, and
 * report how far apart the two outputs are.
 *
 * This compares two of our own models. It says nothing about real MBX
 * hardware.
 *
 * The draw: one TRIANGLE_STRIP quad, per-vertex colour x texture (GL_MODULATE
 * on MBX, gl_FragColor = col * texture2D(s, uv) on ngl), bilinear, clamp to
 * edge, no blending, into a 240x240 ARGB8888 target. MBX gets a pass-through
 * draw (no vertex program, pixel coordinates); ngl gets the same corners in
 * NDC.
 *
 * Build/run: tools/mbxhost/run.sh
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include "nano7_mbxr.h"
#include "ngl.h"

/* ------------------------------------------------------------------ */
/* fake physical RAM (see stub/exec/memory.h)                           */

#define RAM_BASE 0x08000000u
#define RAM_SIZE (32u << 20)
uint8_t *mbxhost_ram;
struct AddressSpace { int dummy; } address_space_memory;
unsigned long mbxhost_bad_access;

static uint32_t pa_next = RAM_BASE + 0x10000;   /* bump allocator, 4 KB pages */

static uint32_t pa_alloc(uint32_t len)
{
    uint32_t pa = pa_next;

    pa_next += (len + 0xfffu) & ~0xfffu;
    if (pa_next > RAM_BASE + RAM_SIZE) {
        fprintf(stderr, "fake RAM exhausted\n");
        exit(2);
    }
    return pa;
}

static uint8_t *ram(uint32_t pa) { return mbxhost_ram + (pa - RAM_BASE); }

static void wr32(uint32_t pa, uint32_t v)
{
    uint8_t *p = ram(pa);

    p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24;
}

static uint32_t rd32(uint32_t pa)
{
    const uint8_t *p = ram(pa);

    return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}

/* ------------------------------------------------------------------ */
/* MBX core registers and MMU (nano7_mbxr.c mmu_pa, ~line 1587)         */

#define CORE_WORDS 0x800
static uint32_t core[CORE_WORDS];               /* 0x3b000000.. as words */

/* core +0x1000 + 4n = physical address of page table n; table n maps GPU VA
 * n * 4 MB .. (n + 1) * 4 MB, 1024 entries, entry = page PA | flags (the
 * renderer masks the low 12 bits and wants PA in 0x08000000..0x0c000000). */
static void mmu_map(uint32_t va, uint32_t pa, uint32_t len)
{
    uint32_t end = va + len;

    for (va &= ~0xfffu, pa &= ~0xfffu; va < end; va += 0x1000, pa += 0x1000) {
        unsigned n = (va >> 22) & 7;

        if (!core[(0x1000 >> 2) + n]) {
            uint32_t pt = pa_alloc(0x1000);

            memset(ram(pt), 0, 0x1000);
            core[(0x1000 >> 2) + n] = pt;
        }
        wr32(core[(0x1000 >> 2) + n] + ((va >> 12) & 0x3ff) * 4, pa | 1u);
    }
}

#define FB_W 240
#define FB_H 240
#define TEX_VA 0x00100000u      /* GPU VA of the texture (>> 7 into layer word 1) */
#define TGT_VA 0x00800000u      /* GPU VA of the render target */
#define BG_ARGB 0x01000000u     /* background: A = 1, rgb 0 (nonzero: 0 means black) */

static uint32_t tgt_pa;

static void setup_target(void)
{
    tgt_pa = pa_alloc(FB_W * FB_H * 4);
    mmu_map(TGT_VA, tgt_pa, FB_W * FB_H * 4);
    core[0x65c >> 2] = TGT_VA;              /* target GPU VA */
    core[0x660 >> 2] = FB_W;                /* stride in pixels */
    core[0x654 >> 2] = (FB_W - 1u) << 16;   /* last x */
    core[0x658 >> 2] = (FB_H - 1u) << 16;   /* last y */
    core[0x650 >> 2] = 0;                   /* PBE: linear ARGB8888 */
    core[0x63c >> 2] = BG_ARGB;             /* background colour */
    core[0x60c >> 2] = 0;                   /* no background object: no preserve */
}

/* ------------------------------------------------------------------ */
/* texture images (RGBA8 bytes, row 0 = v 0)                            */

static unsigned rnd_state;
static unsigned rnd(void) { rnd_state = rnd_state * 1103515245u + 12345u; return rnd_state >> 8; }

enum { IMG_RANDOM, IMG_GRADIENT, IMG_WHITE };

static uint8_t *make_image(int w, int h, int kind, unsigned seed)
{
    uint8_t *img = malloc((size_t)w * h * 4);
    int x, y;

    rnd_state = seed;
    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            uint8_t *p = img + ((size_t)y * w + x) * 4;

            if (kind == IMG_RANDOM) {
                p[0] = rnd(); p[1] = rnd(); p[2] = rnd(); p[3] = rnd();
            } else if (kind == IMG_GRADIENT) {
                p[0] = (uint8_t)(x * 255 / (w - 1));
                p[1] = (uint8_t)(y * 255 / (h - 1));
                p[2] = (uint8_t)((x + y) * 255 / (w + h - 2));
                p[3] = (uint8_t)(255 - (x + 2 * y) * 127 / (w + 2 * h - 3));
            } else {
                p[0] = p[1] = p[2] = p[3] = 255;
            }
        }
    }
    return img;
}

/* RGBA bytes -> the ARGB8888 word the renderer reads with ldl_le_p (texel
 * B, G, R, A in memory; combine() takes R from bits 23:16, nano7_mbxr.c ~2240) */
static uint32_t argb(const uint8_t *p)
{
    return (uint32_t)p[3] << 24 | (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2];
}

/* nano7_mbxr.c twiddle(), copied: Morton order with y in the low bit, the
 * extra bits of the longer side on top */
static unsigned twiddle(unsigned x, unsigned y, unsigned lw, unsigned lh)
{
    unsigned i = 0, b, o = 0, m = lw < lh ? lw : lh;

    for (b = 0; b < m; b++) {
        i |= ((y >> b) & 1) << o++;
        i |= ((x >> b) & 1) << o++;
    }
    if (lw > m) {
        i |= (x >> m) << o;
    } else if (lh > m) {
        i |= (y >> m) << o;
    }
    return i;
}

/* ------------------------------------------------------------------ */
/* MBX texture upload: three ways to give the renderer a w x h image     */

enum { MBX_TWIDDLED, MBX_POT_COPY, MBX_STRIDED };
static const char *mbx_mode_name[] = { "twiddled POT", "POT copy (twiddled, pad = edge)",
                                       "strided linear (POT size, stride 8n)" };

typedef struct MbxTexOut {
    uint32_t w0, w1;            /* layer words 0 and 1 */
    float umax, vmax;           /* uv of the image's far edge */
    unsigned alloc_bytes;       /* GPU memory used */
} MbxTexOut;

static unsigned ilog2_ceil(unsigned v) { unsigned l = 0; while ((1u << l) < v) l++; return l; }

/* Layer word 0 (nano7_mbxr.c mbxr_tex_params ~1677, TEX_CLAMP_* ~1670):
 * bits 31 / 29 clamp S / T, 27:24 log2(w) - 3, 23:20 log2(h) - 3, 16:12
 * format (0x19 = ARGB8888; bit 12 set = twiddled, clear + stride = strided,
 * load_tex ~1996), bits 10:9 = 0x600 as in every captured driver word
 * (0x03319600, ignored by the renderer), bit 0 = stride / 8 bit 0.
 * Layer word 1 (load_tex ~1992, TEX_BILINEAR ~1647): bit 31 bilinear, bits
 * 24:18 stride / 8 bits 7:1, bits 17:0 GPU VA >> 7. Bits 28:25 are the
 * driver's LOD adjust (0x92 = LINEAR seen in captures, 9 twiddled / 7
 * linear in n72-gles), ignored by the renderer. */
static MbxTexOut mbx_upload(const uint8_t *img, int w, int h, int mode)
{
    MbxTexOut o = { 0 };
    unsigned lw = ilog2_ceil((unsigned)w), lh = ilog2_ceil((unsigned)h);
    unsigned W = 1u << lw, H = 1u << lh, x, y;
    uint32_t pa;

    if (lw < 3) lw = 3, W = 8;
    if (lh < 3) lh = 3, H = 8;
    if (mode == MBX_TWIDDLED && (W != (unsigned)w || H != (unsigned)h)) {
        fprintf(stderr, "twiddled upload needs a POT image\n");
        exit(2);
    }
    o.umax = (float)w / W;
    o.vmax = (float)h / H;
    if (mode == MBX_STRIDED) {
        unsigned stride = ((unsigned)w + 7) & ~7u, s8 = stride / 8;

        o.alloc_bytes = stride * H * 4;
        pa = pa_alloc(o.alloc_bytes);
        mmu_map(TEX_VA, pa, o.alloc_bytes);
        for (y = 0; y < H; y++) {
            for (x = 0; x < stride; x++) {
                unsigned sx = x < (unsigned)w ? x : (unsigned)w - 1;   /* pad: edge */
                unsigned sy = y < (unsigned)h ? y : (unsigned)h - 1;

                wr32(pa + (y * stride + x) * 4, argb(img + ((size_t)sy * w + sx) * 4));
            }
        }
        o.w0 = 0xa0000000u | (lw - 3) << 24 | (lh - 3) << 20 | 0x18000u | 0x600u | (s8 & 1);
        o.w1 = 0x8e000000u | ((s8 >> 1) & 0x7f) << 18 | (TEX_VA >> 7);
    } else {
        o.alloc_bytes = W * H * 4;
        pa = pa_alloc(o.alloc_bytes);
        mmu_map(TEX_VA, pa, o.alloc_bytes);
        for (y = 0; y < H; y++) {
            for (x = 0; x < W; x++) {
                unsigned sx = x < (unsigned)w ? x : (unsigned)w - 1;   /* pad: edge */
                unsigned sy = y < (unsigned)h ? y : (unsigned)h - 1;

                wr32(pa + twiddle(x, y, lw, lh) * 4, argb(img + ((size_t)sy * w + sx) * 4));
            }
        }
        o.w0 = 0xa0000000u | (lw - 3) << 24 | (lh - 3) << 20 | 0x19000u | 0x600u;
        o.w1 = 0x92000000u | (TEX_VA >> 7);
    }
    return o;
}

/* ------------------------------------------------------------------ */
/* the quad                                                             */

typedef struct Quad {
    float x0, y0, x1, y1;       /* pixel rectangle (row 0 = v 0 side) */
    uint8_t col[4][4];          /* RGBA per vertex: (x0,y0) (x1,y0) (x0,y1) (x1,y1) */
} Quad;

static uint32_t fbits(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }

/* TA words of one draw (nano7_mbxr.c header ~8-25 and mbxr_doorbell ~1520-1575):
 *   0x10000027      draw, dirty blocks b0 ISP, b1 alpha test, b2 layer 0, b5 format
 *   ISP 0x22620e80  src ONE / dst ZERO (31:29 = 1, 28:26 = 0; ~110), bit 25 as
 *                   the driver's opaque word, bit 22 Gouraud (~116), bit 21 the
 *                   driver's base bit, bit 17 textured (1 pass), 11:9 = 7
 *                   ALWAYS, bit 7 no depth write. (Pass-through draws skip
 *                   the depth test anyway: store_tri ~535.)
 *   b1 0xe0000000   alpha test ALWAYS (~262)
 *   layer 0         w0, w1 from mbx_upload, w2 0x86084610 = MODULATE T * P
 *                   for colour and alpha (combine comment ~2160)
 *   fmt 0x2503      slot 0 position 3 floats, slot 2 colour packed (5),
 *                   slot 3 uv 2 floats (attr_words ~476, draw ~1155)
 *   0x40020000      strip, no culling (PRIM_CULL ~255)
 *   0xb00b0800      control word: bit 30 clear = no vertex program, pixel
 *                   coordinates (DRAW_VGP ~118; the driver's clears use it)
 *   4 x (x, y, z, 0xAABBGGRR, u, v)
 * then a second segment 0xf0000000 (end of the scene's list). */
static uint32_t control_w1_clear;   /* negative control: bits cleared from layer word 1 */

static unsigned build_ta(uint32_t *s, const Quad *q, const MbxTexOut *t)
{
    static const int cx[4] = { 0, 1, 0, 1 }, cy[4] = { 0, 0, 1, 1 };
    unsigned n = 0, i;

    s[n++] = 0x10000027u;
    s[n++] = 0x22620e80u;
    s[n++] = 0xe0000000u;
    s[n++] = t->w0;
    s[n++] = t->w1 & ~control_w1_clear;
    s[n++] = 0x86084610u;
    s[n++] = 0x00002503u;
    s[n++] = 0x40020000u;
    s[n++] = 0xb00b0800u;
    for (i = 0; i < 4; i++) {
        const uint8_t *c = q->col[i];

        s[n++] = fbits(cx[i] ? q->x1 : q->x0);
        s[n++] = fbits(cy[i] ? q->y1 : q->y0);
        s[n++] = fbits(0.f);
        s[n++] = (uint32_t)c[3] << 24 | (uint32_t)c[2] << 16 | (uint32_t)c[1] << 8 | c[0];
        s[n++] = fbits(cx[i] ? t->umax : 0.f);
        s[n++] = fbits(cy[i] ? t->vmax : 0.f);
    }
    return n;
}

static MbxR *mbx;

/* render with the MBX model; out = RGBA8 rows, row 0 = y 0 */
static void mbx_render_quad(const Quad *q, const uint8_t *img, int w, int h, int mode,
                            uint8_t *out, MbxTexOut *info, int dump)
{
    uint32_t s[64];
    unsigned n, i;
    uint32_t mark = pa_next;
    MbxTexOut t;

    t = mbx_upload(img, w, h, mode);
    n = build_ta(s, q, &t);
    if (dump) {
        printf("  TA segment 1 (%u words):", n);
        for (i = 0; i < n; i++) printf("%s%08x", i % 6 == 3 ? "\n    " : " ", s[i]);
        printf("\n  TA segment 2: f0000000\n");
    }
    for (i = 0; i < FB_W * FB_H; i++) wr32(tgt_pa + i * 4, 0xdeadbeefu);
    mbxr_scene_begin(mbx);
    for (i = 0; i < n; i++) mbxr_fifo_word(mbx, s[i]);
    mbxr_doorbell(mbx, 1);
    mbxr_fifo_word(mbx, 0xf0000000u);
    mbxr_doorbell(mbx, 1);
    mbxr_render(mbx, core);
    for (i = 0; i < FB_W * FB_H; i++) {
        uint32_t p = rd32(tgt_pa + i * 4);

        out[i * 4 + 0] = p >> 16;
        out[i * 4 + 1] = p >> 8;
        out[i * 4 + 2] = p;
        out[i * 4 + 3] = p >> 24;
    }
    /* drop the texture (and the page tables it made) for the next case:
     * keep the target's table, clear the texture region's table */
    core[(0x1000 >> 2) + ((TEX_VA >> 22) & 7)] = 0;
    pa_next = mark;
    if (info) *info = t;
}

/* ------------------------------------------------------------------ */
/* ngl                                                                  */

#define GL_TRIANGLE_STRIP 5
#define GL_COLOR_BUFFER_BIT 0x4000
#define GL_BLEND 0x0BE2
#define GL_FLOAT 0x1406
#define GL_UNSIGNED_BYTE 0x1401
#define GL_RGBA 0x1908
#define GL_TEXTURE_2D 0x0DE1
#define GL_TEXTURE_MAG_FILTER 0x2800
#define GL_TEXTURE_MIN_FILTER 0x2801
#define GL_TEXTURE_WRAP_S 0x2802
#define GL_TEXTURE_WRAP_T 0x2803
#define GL_LINEAR 0x2601
#define GL_CLAMP_TO_EDGE 0x812F
#define GL_FRAGMENT_SHADER 0x8B30
#define GL_VERTEX_SHADER 0x8B31
#define GL_LINK_STATUS 0x8B82
#define GL_FRAMEBUFFER 0x8D40
#define GL_RENDERBUFFER 0x8D41
#define GL_RGBA8_OES 0x8058
#define GL_COLOR_ATTACHMENT0 0x8CE0

static const char *VS = "attribute vec4 p; attribute vec2 t; attribute vec4 k; varying vec2 uv; varying vec4 col;"
                        "void main(){ gl_Position = p; uv = t; col = k; }";
static const char *FS = "precision mediump float; uniform sampler2D s; varying vec2 uv; varying vec4 col;"
                        "void main(){ gl_FragColor = col * texture2D(s, uv); }";
static unsigned ngl_prog;
static int ngl_blend_on;

static void ngl_setup(void)
{
    ngl_ctx *c = ngl_create(NULL);
    unsigned fb, rb, v, f;
    int ok = 0;

    ngl_make_current(c);
    ngl_glGenFramebuffers(1, &fb); ngl_glBindFramebuffer(GL_FRAMEBUFFER, fb);
    ngl_glGenRenderbuffers(1, &rb); ngl_glBindRenderbuffer(GL_RENDERBUFFER, rb);
    ngl_glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8_OES, FB_W, FB_H);
    ngl_glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb);
    ngl_glViewport(0, 0, FB_W, FB_H);
    for (int a = 0; a < 3; a++) ngl_glEnableVertexAttribArray((unsigned)a);
    v = ngl_glCreateShader(GL_VERTEX_SHADER); f = ngl_glCreateShader(GL_FRAGMENT_SHADER);
    ngl_glShaderSource(v, 1, &VS, NULL); ngl_glCompileShader(v);
    ngl_glShaderSource(f, 1, &FS, NULL); ngl_glCompileShader(f);
    ngl_prog = ngl_glCreateProgram();
    ngl_glAttachShader(ngl_prog, v); ngl_glAttachShader(ngl_prog, f);
    ngl_glBindAttribLocation(ngl_prog, 0, "p"); ngl_glBindAttribLocation(ngl_prog, 1, "t");
    ngl_glBindAttribLocation(ngl_prog, 2, "k");
    ngl_glLinkProgram(ngl_prog);
    ngl_glGetProgramiv(ngl_prog, GL_LINK_STATUS, &ok);
    if (!ok) { fprintf(stderr, "ngl link failed\n"); exit(2); }
}

/* render with ngl; out = RGBA8 rows, row 0 = window y 0 (glReadPixels order) */
static void ngl_draw_tex(const Quad *q, unsigned tx, uint8_t *out);
static void ngl_render_quad(const Quad *q, const uint8_t *img, int w, int h, uint8_t *out)
{
    unsigned tx;

    ngl_glGenTextures(1, &tx); ngl_glBindTexture(GL_TEXTURE_2D, tx);
    ngl_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    ngl_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    ngl_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    ngl_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    ngl_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    ngl_draw_tex(q, tx, out);
    ngl_glDeleteTextures(1, &tx);
}
/* draw q with texture tx (already filled) into the bound framebuffer and read it back */
static void ngl_draw_tex(const Quad *q, unsigned tx, uint8_t *out)
{
    static const int cx[4] = { 0, 1, 0, 1 }, cy[4] = { 0, 0, 1, 1 };
    float P[16], T[8], K[16];
    ngl_glClearColor(0, 0, 0, 1.f / 255); ngl_glClear(GL_COLOR_BUFFER_BIT);
    ngl_glBindTexture(GL_TEXTURE_2D, tx);
    ngl_glUseProgram(ngl_prog); ngl_glUniform1i(ngl_glGetUniformLocation(ngl_prog, "s"), 0);
    if (ngl_blend_on) ngl_glEnable(GL_BLEND); else ngl_glDisable(GL_BLEND);
    for (int i = 0; i < 4; i++) {
        float px = cx[i] ? q->x1 : q->x0, py = cy[i] ? q->y1 : q->y0;

        P[i * 4 + 0] = px * 2.f / FB_W - 1.f;
        P[i * 4 + 1] = py * 2.f / FB_H - 1.f;
        P[i * 4 + 2] = 0; P[i * 4 + 3] = 1;
        T[i * 2 + 0] = (float)cx[i]; T[i * 2 + 1] = (float)cy[i];
        for (int k = 0; k < 4; k++) K[i * 4 + k] = q->col[i][k] / 255.f;
    }
    ngl_glVertexAttribPointer(0, 4, GL_FLOAT, 0, 0, P);
    ngl_glVertexAttribPointer(1, 2, GL_FLOAT, 0, 0, T);
    ngl_glVertexAttribPointer(2, 4, GL_FLOAT, 0, 0, K);
    ngl_glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    ngl_glReadPixels(0, 0, FB_W, FB_H, GL_RGBA, GL_UNSIGNED_BYTE, out);
}

/* ------------------------------------------------------------------ */
/* comparison                                                           */

static uint8_t A[FB_W * FB_H * 4], B[FB_W * FB_H * 4];
static uint8_t cov_ngl[FB_W * FB_H], cov_mbx[FB_W * FB_H];

/* coverage: white texture, white colour -> covered pixels are 255 alpha,
 * the background has alpha 1 */
static void coverage(const Quad *q0, int w, int h, int mode, long *only_n, long *only_m, long *both)
{
    Quad q = *q0;
    uint8_t *img = make_image(w, h, IMG_WHITE, 0);

    memset(q.col, 255, sizeof q.col);
    ngl_render_quad(&q, img, w, h, A);
    mbx_render_quad(&q, img, w, h, mode, B, NULL, 0);
    free(img);
    *only_n = *only_m = *both = 0;
    for (int i = 0; i < FB_W * FB_H; i++) {
        cov_ngl[i] = A[i * 4 + 3] == 255;
        cov_mbx[i] = B[i * 4 + 3] == 255;
        *only_n += cov_ngl[i] && !cov_mbx[i];
        *only_m += cov_mbx[i] && !cov_ngl[i];
        *both += cov_ngl[i] && cov_mbx[i];
    }
}

static int failures;

static void compare_case(const char *name, const Quad *q, int w, int h, int kind, unsigned seed,
                         int mode, int dump)
{
    uint8_t *img = make_image(w, h, kind, seed);
    long on, om, both, gt1 = 0, gt4 = 0, nz = 0, hist[6] = { 0 };
    int maxe[4] = { 0 }, mx = -1, my = -1, mxe = -1;
    double sum[4] = { 0 };
    MbxTexOut t;

    coverage(q, w, h, mode, &on, &om, &both);
    ngl_render_quad(q, img, w, h, A);
    mbx_render_quad(q, img, w, h, mode, B, &t, dump);
    for (int i = 0; i < FB_W * FB_H; i++) {
        int m = 0;

        if (!cov_ngl[i] || !cov_mbx[i]) continue;
        for (int k = 0; k < 4; k++) {
            int e = abs((int)A[i * 4 + k] - (int)B[i * 4 + k]);

            sum[k] += e;
            if (e > maxe[k]) maxe[k] = e;
            if (e > m) m = e;
        }
        gt1 += m > 1;
        gt4 += m > 4;
        nz += m > 0;
        hist[m < 5 ? m : 5]++;
        if (m > mxe) { mxe = m; mx = i % FB_W; my = i / FB_W; }
    }
    printf("%s\n", name);
    printf("  MBX texture: %s, layer w0 %08x w1 %08x, uv max (%.6f, %.6f), %u bytes GPU memory\n",
           mbx_mode_name[mode], t.w0, t.w1 & ~control_w1_clear, t.umax, t.vmax, t.alloc_bytes);
    printf("  coverage: %ld both, %ld ngl only, %ld MBX only\n", both, on, om);
    printf("  max |err| R %d G %d B %d A %d; mean |err| R %.4f G %.4f B %.4f A %.4f\n",
           maxe[0], maxe[1], maxe[2], maxe[3], sum[0] / both, sum[1] / both, sum[2] / both,
           sum[3] / both);
    printf("  pixels: %ld differ, %ld differ by >1, %ld by >4 (of %ld); max-err histogram "
           "0:%ld 1:%ld 2:%ld 3:%ld 4:%ld 5+:%ld\n", nz, gt1, gt4, both, hist[0], hist[1], hist[2],
           hist[3], hist[4], hist[5]);
    if (mxe > 0) {
        int i = my * FB_W + mx;

        printf("  worst pixel (%d,%d): ngl %02x%02x%02x%02x MBX %02x%02x%02x%02x (RGBA)\n", mx, my,
               A[i * 4], A[i * 4 + 1], A[i * 4 + 2], A[i * 4 + 3], B[i * 4], B[i * 4 + 1],
               B[i * 4 + 2], B[i * 4 + 3]);
    }
    if (!both || mbxhost_bad_access) {
        printf("  FAIL: %s\n", !both ? "nothing drawn" : "renderer touched memory outside fake RAM");
        failures++;
    }
    free(img);
}

#include "ngl_mbx_ta.h"

/* [G] guest self-test reference: the exact words guest/ng_mbx.c submits (untagged, as the
 * kernel streams them), rendered by the model; prints the hash the guest must log */
static void guest_ref(void)
{
    static uint8_t img[314 * 314 * 4];
    static uint32_t tex[512 * 512];
    uint32_t s[64], w0, w1, mark = pa_next, pa, out[FB_W * FB_H];
    ngm_quad q;
    unsigned n, i;

    ngm_selftest_image(img);
    ngm_selftest_quad(&q);
    ngm_pot_copy(tex, img, 314, 314);
    pa = pa_alloc(sizeof tex);
    mmu_map(TEX_VA, pa, sizeof tex);
    for (i = 0; i < 512 * 512; i++) wr32(pa + i * 4, tex[i]);
    ngm_layer_pot(314, 314, TEX_VA, &w0, &w1);
    n = ngm_build_ta(s, &q, w0, w1, 314.f / 512, 314.f / 512, 0);
    for (i = 0; i < FB_W * FB_H; i++) wr32(tgt_pa + i * 4, 0xdeadbeefu);
    mbxr_scene_begin(mbx);
    for (i = 0; i < n; i++) mbxr_fifo_word(mbx, s[i]);
    mbxr_doorbell(mbx, 1);
    mbxr_fifo_word(mbx, 0xf0000000u);
    mbxr_doorbell(mbx, 1);
    mbxr_render(mbx, core);
    for (i = 0; i < FB_W * FB_H; i++) out[i] = rd32(tgt_pa + i * 4);
    printf("[G] guest self-test reference: words %u w0 %08x w1 %08x fnv %08x px(0,0) %08x px(120,120) %08x px(239,239) %08x\n",
           n, w0, w1, ngm_fnv(out, FB_W * FB_H), out[0], out[120 * FB_W + 120], out[FB_W * FB_H - 1]);
    core[(0x1000 >> 2) + ((TEX_VA >> 22) & 7)] = 0;
    pa_next = mark;
}


/* [H] the M2b offload end to end on the host: ngl's mbx_try qualifies the draw and calls this
 * hook, which renders with the model exactly as guest/ng_mbx.c will (POT copy, shared words) */
static uint32_t h_out[FB_W * FB_H];
static int h_calls, h_maxe, h_ring = -1;
static unsigned h_gen;
static int host_mbx_draw(const ngl_mbx_quad *q, int copy)
{
    static uint32_t tex[1024 * 1024];
    uint32_t s[64], w0, w1, mark = pa_next, pa;
    unsigned lw = ngm_log2_ceil((unsigned)q->tw), lh = ngm_log2_ceil((unsigned)q->th), n, i;
    float u[4], v[4];

    if (q->dw != FB_W || q->dh != FB_H) return 0;
    h_calls++; h_gen = q->tex_gen;
    /* as guest/ng_mbx.c: with uv in [0,1] only the reachable (tw+1) x (th+1) texels are written;
     * the rest is garbage here, so a read outside that region shows up in H1/H2 */
    for (i = 0; i < (1u << lw << lh); i++) tex[i] = 0xff00ff00u;
    if (q->uv01) ngm_pot_copy_part(tex, q->tex, (unsigned)q->tw, (unsigned)q->th, (unsigned)q->tw + 1u, (unsigned)q->th + 1u);
    else ngm_pot_copy(tex, q->tex, (unsigned)q->tw, (unsigned)q->th);
    pa = pa_alloc((4u << lw) << lh);
    mmu_map(TEX_VA, pa, (4u << lw) << lh);
    for (i = 0; i < (1u << lw << lh); i++) wr32(pa + i * 4, tex[i]);
    ngm_layer_pot((unsigned)q->tw, (unsigned)q->th, TEX_VA, &w0, &w1);
    for (i = 0; i < 4; i++) { u[i] = q->u[i] * q->tw / (float)(1u << lw); v[i] = q->v[i] * q->th / (float)(1u << lh); }
    n = ngm_build_ta_uv(s, q->x0, q->y0, q->x1, q->y1, q->col, u, v, w0, w1, 0);
    core[0x63c >> 2] = 0xff00ff00u;   /* background unlike ngl's clear: a copied uncovered pixel shows */
    mbxr_scene_begin(mbx);
    for (i = 0; i < n; i++) mbxr_fifo_word(mbx, s[i]);
    mbxr_doorbell(mbx, 1);
    mbxr_fifo_word(mbx, 0xf0000000u);
    mbxr_doorbell(mbx, 1);
    mbxr_render(mbx, core);
    core[0x63c >> 2] = BG_ARGB;
    for (i = 0; i < FB_W * FB_H; i++) h_out[i] = rd32(tgt_pa + i * 4);
    core[(0x1000 >> 2) + ((TEX_VA >> 22) & 7)] = 0;
    pa_next = mark;
    if (copy)
        for (int y = q->cy0; y < q->cy1; y++)
            for (int x = q->cx0; x < q->cx1; x++) {
                uint32_t w = h_out[y * FB_W + x]; uint8_t *d = q->dst + ((long)y * q->dstride + x) * 4;
                d[0] = (uint8_t)(w >> 16); d[1] = (uint8_t)(w >> 8); d[2] = (uint8_t)w; d[3] = (uint8_t)(w >> 24);
            }
    return 1;
}
static void host_mbx_compare(const ngl_mbx_quad *q, int ring)
{
    h_maxe = 0; h_ring = ring;
    for (int y = q->cy0; y < q->cy1; y++)
        for (int x = q->cx0; x < q->cx1; x++) {
            uint32_t w = h_out[y * FB_W + x]; const uint8_t *d = q->dst + ((long)y * q->dstride + x) * 4;
            int e[4] = { abs(d[0] - (int)(w >> 16 & 255)), abs(d[1] - (int)(w >> 8 & 255)), abs(d[2] - (int)(w & 255)), abs(d[3] - (int)(w >> 24)) };
            for (int k = 0; k < 4; k++) if (e[k] > h_maxe) h_maxe = e[k];
        }
}
static void offload_cases(void)
{
    static uint8_t cpu[FB_W * FB_H * 4], off[FB_W * FB_H * 4];
    uint8_t *img = make_image(314, 314, IMG_RANDOM, 13);
    Quad q = { -2, -2, 239, 239, { { 0 } } };
    unsigned long st0[4];
    int maxe = 0; long diff_out = 0, cov = 0;

    rnd_state = 1000;
    for (int v = 0; v < 4; v++) for (int k = 0; k < 4; k++) q.col[v][k] = (uint8_t)(51 + rnd() % 205);
    printf("\n== [H] M2b offload through ngl (mbx_try + hook), face quad 314 -> 241 px, per-vertex colour\n");
    ngl_mbx_draw = NULL; ngl_render_quad(&q, img, 314, 314, cpu);
    ngl_mbx_draw = host_mbx_draw; ngl_mbx_compare = host_mbx_compare;
    memcpy(st0, ngl_mbx_stats, sizeof st0); h_calls = 0;
    ngl_render_quad(&q, img, 314, 314, off);
    for (int i = 0; i < FB_W * FB_H; i++) {
        int x = i % FB_W, y = i / FB_W, in = x <= 238 && y <= 238;
        for (int k = 0; k < 4; k++) {
            int e = abs(cpu[i * 4 + k] - off[i * 4 + k]);
            if (in && e > maxe) maxe = e;
            if (!in && e) diff_out++;
        }
        cov += in;
    }
    printf("[H1] copy mode: offered %lu drawn %lu hook calls %d; max |err| inside %d, outside px changed %ld\n",
           ngl_mbx_stats[0] - st0[0], ngl_mbx_stats[1] - st0[1], h_calls, maxe, diff_out);
    if (ngl_mbx_stats[1] - st0[1] != 1 || maxe > 1 || diff_out) { printf("  FAIL\n"); failures++; }
    ngl_mbx_check = 1; memcpy(st0, ngl_mbx_stats, sizeof st0); h_ring = -1;
    ngl_render_quad(&q, img, 314, 314, off);
    printf("[H2] check mode: compared %lu, reported max |err| %d, ring changed %d, CPU result kept %s\n",
           ngl_mbx_stats[3] - st0[3], h_maxe, h_ring, memcmp(cpu, off, sizeof cpu) ? "NO" : "yes");
    if (ngl_mbx_stats[3] - st0[3] != 1 || h_maxe > 1 || h_ring != 0 || memcmp(cpu, off, sizeof cpu)) { printf("  FAIL\n"); failures++; }
    ngl_mbx_check = 0; ngl_blend_on = 1; memcpy(st0, ngl_mbx_stats, sizeof st0);
    ngl_render_quad(&q, img, 314, 314, off);
    printf("[H3] blend on: offered %lu (must be 0)\n", ngl_mbx_stats[0] - st0[0]);
    if (ngl_mbx_stats[0] != st0[0]) { printf("  FAIL\n"); failures++; }
    ngl_blend_on = 0;
    {   /* [H4] magnified 100 -> 150 px: the last pixels sample between texel 99 and the pad texel 100 */
        uint8_t *im2 = make_image(100, 100, IMG_RANDOM, 21);
        Quad m = { 0, 0, 150, 150, { { 0 } } };
        int e4 = 0;
        memcpy(m.col, q.col, sizeof m.col);
        ngl_mbx_draw = NULL; ngl_render_quad(&m, im2, 100, 100, cpu);
        ngl_mbx_draw = host_mbx_draw; memcpy(st0, ngl_mbx_stats, sizeof st0);
        ngl_render_quad(&m, im2, 100, 100, off);
        for (int i = 0; i < FB_W * FB_H * 4; i++) { int e = abs(cpu[i] - off[i]); if (e > e4) e4 = e; }
        printf("[H4] magnified 100 -> 150 px: drawn %lu, max |err| %d\n", ngl_mbx_stats[1] - st0[1], e4);
        if (ngl_mbx_stats[1] - st0[1] != 1 || e4 > 1) { printf("  FAIL\n"); failures++; }
        free(im2);
    }
    {   /* [H5] texture versions: the MBX path skips re-uploading a texture whose tex_gen it has seen,
         * so tex_gen must stay put between draws and change on every way the pixels can change */
        unsigned tx, fb, main_fb = 0, g[6];
        int ok = 1;
        uint8_t px[4] = { 1, 2, 3, 255 };
        ngl_glGetIntegerv(0x8CA6 /* GL_FRAMEBUFFER_BINDING */, (int *)&main_fb);
        ngl_glGenTextures(1, &tx); ngl_glBindTexture(GL_TEXTURE_2D, tx);
        ngl_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 314, 314, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
        ngl_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        ngl_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        ngl_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        ngl_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        ngl_mbx_draw = host_mbx_draw;
        ngl_draw_tex(&q, tx, off); g[0] = h_gen;
        ngl_draw_tex(&q, tx, off); g[1] = h_gen;                       /* no write: same */
        ngl_glBindTexture(GL_TEXTURE_2D, tx);
        ngl_glTexSubImage2D(GL_TEXTURE_2D, 0, 7, 7, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
        ngl_draw_tex(&q, tx, off); g[2] = h_gen;                       /* sub-image */
        ngl_glGenFramebuffers(1, &fb); ngl_glBindFramebuffer(GL_FRAMEBUFFER, fb);
        ngl_glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tx, 0);
        ngl_glClearColor(1, 0, 0, 1); ngl_glClear(GL_COLOR_BUFFER_BIT);
        ngl_glBindFramebuffer(GL_FRAMEBUFFER, main_fb);
        ngl_draw_tex(&q, tx, off); g[3] = h_gen;                       /* rendered into */
        ngl_glBindTexture(GL_TEXTURE_2D, tx);
        ngl_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 314, 314, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
        ngl_draw_tex(&q, tx, off); g[4] = h_gen;                       /* re-specified */
        ngl_draw_tex(&q, tx, off); g[5] = h_gen;
        ok = g[0] && g[1] == g[0] && g[2] != g[1] && g[3] != g[2] && g[4] != g[3] && g[5] == g[4];
        printf("[H5] tex_gen: draw %u, again %u, after sub-image %u, after render-to-texture %u, after re-specify %u, again %u\n",
               g[0], g[1], g[2], g[3], g[4], g[5]);
        if (!ok) { printf("  FAIL\n"); failures++; }
        ngl_glDeleteFramebuffers(1, &fb); ngl_glDeleteTextures(1, &tx);
    }
    ngl_mbx_draw = NULL; ngl_mbx_compare = NULL;
    (void)cov;
    free(img);
}

int main(void)
{
    /* the ngl_ctex_test face quad: 241 x 241 px at (-2, -2), uv 0..1 */
    Quad face = { -2, -2, 239, 239, { { 0 } } };
    /* 1:1: 240 x 240 at (0, 0), uv 0..240/256 of a 256 texture: texel centres on
     * pixel centres (bilinear weights 0) */
    Quad one = { 0, 0, 256, 256, { { 0 } } };
    Quad white;

    mbxhost_ram = calloc(1, RAM_SIZE);
    setup_target();
    mbx = mbxr_new();
    ngl_setup();

    /* per-vertex colours: deterministic, 0.2..1 like ngl_ctex_test */
    rnd_state = 1000;
    for (int v = 0; v < 4; v++)
        for (int k = 0; k < 4; k++) face.col[v][k] = (uint8_t)(51 + rnd() % 205);
    memcpy(one.col, face.col, sizeof one.col);
    white = face;
    memset(white.col, 255, sizeof white.col);

    printf("== 1:1 sanity: 256x256 texture, quad 256x256 at (0,0) (texel = pixel)\n");
    {
        Quad q = one; memset(q.col, 255, sizeof q.col);
        compare_case("[1a] random texels, white colour", &q, 256, 256, IMG_RANDOM, 7, MBX_TWIDDLED, 1);
    }
    compare_case("[1b] random texels, per-vertex colour", &one, 256, 256, IMG_RANDOM, 7, MBX_TWIDDLED, 0);

    printf("\n== POT: 256x256 texture on the 241x241 face quad, uv 0..1 on both\n");
    compare_case("[2a] random texels, white colour", &white, 256, 256, IMG_RANDOM, 11, MBX_TWIDDLED, 0);
    compare_case("[2b] random texels, per-vertex colour", &face, 256, 256, IMG_RANDOM, 11, MBX_TWIDDLED, 0);
    compare_case("[2c] gradient, white colour", &white, 256, 256, IMG_GRADIENT, 0, MBX_TWIDDLED, 0);
    compare_case("[2d] gradient, per-vertex colour", &face, 256, 256, IMG_GRADIENT, 0, MBX_TWIDDLED, 0);

    printf("\n== the watch-face case: 314x314 texture -> 241x241 px (ngl: NPOT 314, uv 0..1)\n");
    printf("   MBX cannot take 314 as a size (layer word 0 holds log2 sizes): two workarounds\n");
    compare_case("[3a] POT copy 512x512, random, white colour", &white, 314, 314, IMG_RANDOM, 13, MBX_POT_COPY, 1);
    compare_case("[3b] POT copy 512x512, random, per-vertex colour", &face, 314, 314, IMG_RANDOM, 13, MBX_POT_COPY, 0);
    compare_case("[3c] POT copy 512x512, gradient, white colour", &white, 314, 314, IMG_GRADIENT, 0, MBX_POT_COPY, 0);
    compare_case("[3d] POT copy 512x512, gradient, per-vertex colour", &face, 314, 314, IMG_GRADIENT, 0, MBX_POT_COPY, 0);
    compare_case("[4a] strided 314 (stride 320) in a 512x512 frame, random, white colour", &white, 314, 314, IMG_RANDOM, 13, MBX_STRIDED, 1);
    compare_case("[4b] strided, random, per-vertex colour", &face, 314, 314, IMG_RANDOM, 13, MBX_STRIDED, 0);
    compare_case("[4c] strided, gradient, white colour", &white, 314, 314, IMG_GRADIENT, 0, MBX_STRIDED, 0);
    compare_case("[4d] strided, gradient, per-vertex colour", &face, 314, 314, IMG_GRADIENT, 0, MBX_STRIDED, 0);

    printf("\n== negative control (must differ): MBX with the bilinear bit cleared (nearest)\n");
    control_w1_clear = 1u << 31;
    compare_case("[5] POT copy, random, white colour, MBX nearest vs ngl bilinear", &white, 314, 314, IMG_RANDOM, 13, MBX_POT_COPY, 0);
    control_w1_clear = 0;

    guest_ref();
    offload_cases();
    printf("\nRESULT: %s (%d failed)\n", failures ? "FAIL" : "DONE", failures);
    return failures != 0;
}
