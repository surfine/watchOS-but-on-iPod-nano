/* ng_soft_tests.c — tests the NanoGLES software backend's implemented subset.
 *
 * Scope: this backend really does clear, mask, scissor and read back RGBA8 into a
 * texture-backed FBO, and it really does refuse everything else. These checks use
 * analytic expectations (the clear colour), so they are independent of any
 * reference rasteriser. They are NOT a GLES2 conformance result.
 */
#include <stdio.h>
#include <string.h>

#include "ng_backend.h"
#include "ng_checked.h"
#include "ng_ops.h"
#include "ng_soft.h"

#define BIT_COLOR 0x4000u
#define EN_SCISSOR 0x0C11u
#define EN_BLEND 0x0BE2u
#define FBO 0x8D40u
#define ATTACH0 0x8CE0u
#define TEX2D 0x0DE1u
#define FB_COMPLETE 0x8CD5u

static ng_backend *B;
static ng_id C;
static ng_gl_call g_c;
static int g_ran, g_failed;

static void check(int cond, const char *what) {
    printf("  %-58s %s\n", what, cond ? "OK" : "FAIL");
    g_ran++;
    if (!cond) g_failed++;
}
static ng_gl_call *start(uint16_t op) {
    memset(&g_c, 0, sizeof g_c);
    g_c.op = op;
    const ng_op_desc *d = ng_op_lookup(op);
    g_c.argc = d ? d->argc : 0;
    return &g_c;
}
#define AR(i, v) (g_c.arg[i] = (ng_arg)(uint64_t)(v))
#define ARF(i, v) (g_c.arg[i] = ng_f32((float)(v)))
static ng_status go(void) { return ng_backend_gl_call(B, C, &g_c); }

static ng_status mk_fbo(int w, int h, ng_id *out_fbo, ng_id *out_tex) {
    ng_id tex = 0, fbo = 0;
    start(NG_OP_GEN_TEXTURES); AR(0, 1); g_c.out = &tex; g_c.out_cap = sizeof tex;
    if (go() != NG_OK || !tex) return NG_IO_ERROR;
    start(NG_OP_BIND_TEXTURE); AR(0, TEX2D); AR(1, tex); if (go() != NG_OK) return NG_IO_ERROR;
    start(NG_OP_TEX_IMAGE_2D);
    AR(0, TEX2D); AR(1, 0); AR(2, NG_GL_RGBA); AR(3, (uint32_t)w); AR(4, (uint32_t)h);
    AR(5, 0); AR(6, NG_GL_RGBA); AR(7, NG_GL_UNSIGNED_BYTE); AR(8, 0);
    if (go() != NG_OK) return NG_IO_ERROR;
    start(NG_OP_GEN_FRAMEBUFFERS); AR(0, 1); g_c.out = &fbo; g_c.out_cap = sizeof fbo;
    if (go() != NG_OK || !fbo) return NG_IO_ERROR;
    start(NG_OP_BIND_FRAMEBUFFER); AR(0, FBO); AR(1, fbo); if (go() != NG_OK) return NG_IO_ERROR;
    start(NG_OP_FRAMEBUFFER_TEXTURE_2D); AR(0, FBO); AR(1, ATTACH0); AR(2, TEX2D); AR(3, tex); AR(4, 0);
    if (go() != NG_OK) return NG_IO_ERROR;
    start(NG_OP_CHECK_FRAMEBUFFER_STATUS); AR(0, FBO);
    if (go() != NG_OK || g_c.result != (int32_t)FB_COMPLETE) return NG_UNSUPPORTED;
    *out_fbo = fbo; *out_tex = tex;
    return NG_OK;
}
static ng_status rd(int w, int h, unsigned char *buf, size_t cap) {
    start(NG_OP_READ_PIXELS);
    AR(0, 0); AR(1, 0); AR(2, (uint32_t)w); AR(3, (uint32_t)h);
    AR(4, NG_GL_RGBA); AR(5, NG_GL_UNSIGNED_BYTE);
    g_c.out = buf; g_c.out_cap = cap;
    return go();
}
static ng_status clear_rgba(float r, float g, float b, float a) {
    start(NG_OP_CLEAR_COLOR); ARF(0, r); ARF(1, g); ARF(2, b); ARF(3, a);
    if (go() != NG_OK) return NG_IO_ERROR;
    start(NG_OP_CLEAR); AR(0, BIT_COLOR);
    return go();
}

int main(void) {
    printf("== NanoGLES software backend tests (implemented subset only) ==\n\n");
    B = ng_soft_create();
    ng_context_desc d = {NG_API_GLES2, 0, 1};
    check(B != NULL, "software backend created");
    check(ng_backend_create_context(B, &d, &C) == NG_OK && C != 0, "context created");
    printf("    backend=%s gl_version=%s\n", ng_backend_name(B), ng_backend_gl_version(B, C));

    printf("[S01] FBO with an RGBA8 colour texture\n");
    ng_id fbo = 0, tex = 0;
    check(mk_fbo(16, 16, &fbo, &tex) == NG_OK, "16x16 texture FBO is complete");

    printf("[S02] clear red then green, and the pixels are really there\n");
    unsigned char buf[16 * 16 * 4];
    check(clear_rgba(1, 0, 0, 1) == NG_OK, "clear to opaque red");
    check(rd(16, 16, buf, sizeof buf) == NG_OK, "readback");
    int all_red = 1;
    for (int i = 0; i < 16 * 16; i++)
        if (buf[i*4] != 255 || buf[i*4+1] != 0 || buf[i*4+2] != 0 || buf[i*4+3] != 255) all_red = 0;
    check(all_red, "all 256 pixels are (255,0,0,255)");
    check(clear_rgba(0, 1, 0, 1) == NG_OK, "clear to opaque green");
    check(rd(16, 16, buf, sizeof buf) == NG_OK, "readback");
    int all_green = 1;
    for (int i = 0; i < 16 * 16; i++)
        if (buf[i*4+1] != 255 || buf[i*4] != 0 || buf[i*4+2] != 0) all_green = 0;
    check(all_green, "all pixels are green - no stale frame");

    printf("[S03] scissor limits the clear\n");
    clear_rgba(0, 1, 0, 1);
    start(NG_OP_ENABLE); AR(0, EN_SCISSOR); check(go() == NG_OK, "SCISSOR_TEST enabled");
    start(NG_OP_SCISSOR); AR(0, 0); AR(1, 0); AR(2, 8); AR(3, 16); go();
    check(clear_rgba(1, 0, 0, 1) == NG_OK, "clear red inside the scissor");
    start(NG_OP_DISABLE); AR(0, EN_SCISSOR); go();
    check(rd(16, 16, buf, sizeof buf) == NG_OK, "readback");
    check(buf[0] == 255 && buf[1] == 0, "left half is red");
    check(buf[(13 * 16 + 13) * 4 + 1] == 255 && buf[(13 * 16 + 13) * 4] == 0,
          "right half is still green");

    printf("[S04] colour mask\n");
    clear_rgba(0, 0, 1, 1);
    start(NG_OP_COLOR_MASK); AR(0, 1); AR(1, 0); AR(2, 0); AR(3, 0); check(go() == NG_OK, "red-only mask");
    check(clear_rgba(0.5f, 0.5f, 0.5f, 1) == NG_OK, "clear grey with the mask on");
    start(NG_OP_COLOR_MASK); AR(0, 1); AR(1, 1); AR(2, 1); AR(3, 1); go();
    check(rd(16, 16, buf, sizeof buf) == NG_OK, "readback");
    printf("    masked clear -> %d,%d,%d,%d\n", buf[0], buf[1], buf[2], buf[3]);
    check(buf[0] == 128 && buf[2] == 255, "red was written (128), blue kept 255: only red is writable");

    printf("[S05] it refuses what it cannot do, instead of pretending\n");
    /* GL_BLEND became implemented in NG-09e, so it is no longer a refusal case.
     * A capability that is still absent must be refused. */
    start(NG_OP_ENABLE); AR(0, 0x0B90 /* GL_STENCIL_TEST */);
    check(go() == NG_UNSUPPORTED, "glEnable(GL_STENCIL_TEST) is refused (no stencil buffer)");
    /* The rasteriser now exists, so "a draw is refused" is no longer true. What
     * must still be true is that it refuses what it cannot honour: a draw with no
     * linked program, and a primitive mode it does not implement. */
    start(NG_OP_DRAW_ARRAYS); AR(0, 4); AR(1, 0); AR(2, 3);
    check(go() == NG_BAD_ARGUMENT, "a draw with no current program is refused");
    start(NG_OP_DRAW_ARRAYS); AR(0, 5 /* GL_TRIANGLE_STRIP */); AR(1, 0); AR(2, 3);
    check(go() == NG_UNSUPPORTED, "an unimplemented primitive mode is refused");
    start(NG_OP_BIND_TEXTURE); AR(0, TEX2D); AR(1, tex); go();
    start(NG_OP_TEX_IMAGE_2D);
    AR(0, TEX2D); AR(1, 0); AR(2, NG_GL_RGBA); AR(3, 4); AR(4, 4);
    AR(5, 0); AR(6, NG_GL_RGB); AR(7, NG_GL_UNSIGNED_BYTE); AR(8, 0);
    check(go() == NG_UNSUPPORTED, "only RGBA/UNSIGNED_BYTE storage is accepted");
    start(NG_OP_TEX_PARAMETERI); AR(0, TEX2D); AR(1, 0x2801); AR(2, 0x2601);
    check(go() == NG_UNSUPPORTED, "a filter change is refused rather than silently ignored");

    printf("[S05b] capability queries answer truthfully instead of being refused\n");
    {
        int32_t q[4] = {0,0,0,0};
        start(NG_OP_GET_INTEGERV); AR(0, 0x8D56 /* IMPLEMENTATION_COLOR_READ_FORMAT */);
        g_c.out = q; g_c.out_cap = sizeof(int32_t);
        check(go() == NG_OK && q[0] == (int32_t)NG_GL_RGBA,
              "GL_IMPLEMENTATION_COLOR_READ_FORMAT reports RGBA (what readback accepts)");
        q[0] = 0;
        start(NG_OP_GET_INTEGERV); AR(0, 0x8D57 /* IMPLEMENTATION_COLOR_READ_TYPE */);
        g_c.out = q; g_c.out_cap = sizeof(int32_t);
        check(go() == NG_OK && q[0] == (int32_t)NG_GL_UNSIGNED_BYTE,
              "GL_IMPLEMENTATION_COLOR_READ_TYPE reports UNSIGNED_BYTE");
        start(NG_OP_GET_SHADER_PRECISION_FORMAT); AR(0, 0x8B31 /* VERTEX */); AR(1, 0x8DF1 /* MEDIUM_FLOAT */);
        g_c.out = q; g_c.out_cap = sizeof q;
        check(go() == NG_OK && q[0] == 127 && q[2] == 23,
              "precision format reports float32 range/mantissa, not a mediump claim");
        start(NG_OP_GET_SHADER_PRECISION_FORMAT); AR(0, 0x8B31); AR(1, 0x1406 /* GL_FLOAT: not a precision pname */);
        g_c.out = q; g_c.out_cap = sizeof q;
        check(go() == NG_UNSUPPORTED, "an unknown precision type is refused, not guessed");
    }

    printf("[S06] incomplete FBO cannot be cleared or read\n");
    ng_id f2 = 0;
    start(NG_OP_GEN_FRAMEBUFFERS); AR(0, 1); g_c.out = &f2; g_c.out_cap = sizeof f2; go();
    start(NG_OP_BIND_FRAMEBUFFER); AR(0, FBO); AR(1, f2); go();
    start(NG_OP_CHECK_FRAMEBUFFER_STATUS); AR(0, FBO); go();
    check(g_c.result != (int32_t)FB_COMPLETE, "an attachment-less FBO reports incomplete");
    check(clear_rgba(1, 1, 1, 1) == NG_UNSUPPORTED, "clearing it is refused");
    check(rd(4, 4, buf, 64) == NG_UNSUPPORTED, "reading from it is refused");

    printf("[S07] readback buffer bounds and pack alignment\n");
    start(NG_OP_BIND_FRAMEBUFFER); AR(0, FBO); AR(1, fbo); go();
    clear_rgba(0, 0, 1, 1);
    check(rd(16, 16, buf, 4) == NG_BAD_ARGUMENT, "a buffer smaller than the span is refused");
    unsigned char canary[4096];
    memset(canary, 0x5A, sizeof canary);
    start(NG_OP_PIXEL_STOREI); AR(0, 0x0D05u); AR(1, 8); check(go() == NG_OK, "PACK_ALIGNMENT = 8");
    size_t span = 0, stride = 0;
    check(ng_pixel_span(3, 2, 4, 8, &span, &stride) == 0 && span == 28, "span of 3x2 RGBA at align 8 is 28");
    start(NG_OP_READ_PIXELS);
    AR(0, 0); AR(1, 0); AR(2, 3); AR(3, 2); AR(4, NG_GL_RGBA); AR(5, NG_GL_UNSIGNED_BYTE);
    g_c.out = canary; g_c.out_cap = span;
    check(go() == NG_OK, "readback fits the exact span");
    check(canary[28] == 0x5A && canary[100] == 0x5A, "canary after the span is untouched");
    start(NG_OP_PIXEL_STOREI); AR(0, 0x0D05u); AR(1, 4); go();

    printf("[S08] context teardown releases storage\n");
    check(ng_backend_destroy_context(B, C) == NG_OK, "context destroyed");
    check(ng_backend_make_current(B, C) == NG_BAD_ARGUMENT, "the destroyed context is not current-able");
    ng_soft_destroy(B);
    printf("\nRESULT: %s (%d checks, %d failed)\n", g_failed ? "FAIL" : "PASS", g_ran, g_failed);
    printf("scope: implemented subset (clear/mask/scissor/readback). Not GLES2 conformance.\n");
    return g_failed ? 1 : 0;
}
