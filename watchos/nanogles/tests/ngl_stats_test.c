/* ngl_stats_test.c - the blitter-share counters in ngl_stats (clear_px,
 * rect_frags, simple_frags) count what they claim.
 * Build/run: tests/run-ngl-stats-test.sh */
#include "ngl.h"
#include <stdio.h>
#include <string.h>

/* GLES2 enum values (ngl keeps its own copy private) */
#define GL_TRIANGLES 4
#define GL_TRIANGLE_STRIP 5
#define GL_COLOR_BUFFER_BIT 0x4000
#define GL_SCISSOR_TEST 0x0C11
#define GL_FLOAT 0x1406
#define GL_FRAGMENT_SHADER 0x8B30
#define GL_VERTEX_SHADER 0x8B31
#define GL_LINK_STATUS 0x8B82
#define GL_FRAMEBUFFER 0x8D40
#define GL_RENDERBUFFER 0x8D41
#define GL_RGBA8_OES 0x8058
#define GL_COLOR_ATTACHMENT0 0x8CE0

#define W 64
#define H 48
static int failed;
static void check(int ok, const char *what, unsigned long long got, unsigned long long want) {
    printf("%s %s: got %llu want %llu\n", ok ? "ok  " : "FAIL", what, got, want);
    if (!ok) failed++;
}

/* fake 2D hardware: owns the memory it allocated, fills on the CPU, records calls */
#include <stdlib.h>
static void *hw_mem; static int hw_allocs, hw_fills, hw_releases; static uint32_t hw_last; static int hw_rect[4];
static void *fh_alloc(int w, int h) { hw_allocs++; return hw_mem = calloc((size_t)w * h, 4); }
static void fh_release(void *b) { if (b == hw_mem) { hw_releases++; free(b); hw_mem = NULL; } }
static int fh_fill(void *b, int w, int h, int x0, int y0, int x1, int y1, uint32_t px) {
    (void)h; if (b != hw_mem) return 0;
    hw_fills++; hw_last = px; hw_rect[0] = x0; hw_rect[1] = y0; hw_rect[2] = x1; hw_rect[3] = y1;
    for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) memcpy((uint8_t *)b + ((long)y * w + x) * 4, &px, 4);
    return 1;
}
static const ngl_hw fake_hw = { fh_alloc, fh_release, fh_fill };

static const char *VS = "attribute vec4 p; void main(){ gl_Position = p; }";
static const char *FS_SIMPLE = "precision mediump float; uniform vec4 c; void main(){ gl_FragColor = c; }";
static const char *FS_LONG =
    "precision mediump float; uniform vec4 c; void main(){ vec4 a = c; for (int i = 0; i < 4; i++) a = a * 0.5 + c * sin(float(i)); gl_FragColor = a; }";

static unsigned prog(const char *fs) {
    unsigned v = ngl_glCreateShader(GL_VERTEX_SHADER), f = ngl_glCreateShader(GL_FRAGMENT_SHADER);
    ngl_glShaderSource(v, 1, &VS, NULL); ngl_glCompileShader(v);
    ngl_glShaderSource(f, 1, &fs, NULL); ngl_glCompileShader(f);
    unsigned p = ngl_glCreateProgram();
    ngl_glAttachShader(p, v); ngl_glAttachShader(p, f);
    ngl_glBindAttribLocation(p, 0, "p"); ngl_glLinkProgram(p);
    int ok = 0; ngl_glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) { printf("FAIL link\n"); failed++; }
    return p;
}

int main(void) {
    ngl_ctx *c = ngl_create(NULL); ngl_make_current(c);
    unsigned fb, rb;
    ngl_glGenFramebuffers(1, &fb); ngl_glBindFramebuffer(GL_FRAMEBUFFER, fb);
    ngl_glGenRenderbuffers(1, &rb); ngl_glBindRenderbuffer(GL_RENDERBUFFER, rb);
    ngl_glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8_OES, W, H);
    ngl_glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb);
    ngl_glViewport(0, 0, W, H);
    ngl_glEnableVertexAttribArray(0);

    /* glClear: whole target, then a scissored 10x7 */
    ngl_glClearColor(0.2f, 0.4f, 0.6f, 1); ngl_glClear(GL_COLOR_BUFFER_BIT);
    ngl_glEnable(GL_SCISSOR_TEST); ngl_glScissor(3, 4, 10, 7); ngl_glClear(GL_COLOR_BUFFER_BIT); ngl_glDisable(GL_SCISSOR_TEST);
    ngl_stats s = ngl_get_stats(c);
    check(s.clear_px == W * H + 70, "clear_px", s.clear_px, W * H + 70);

    /* an axis-aligned quad covering the target, simple shader: every fragment counts */
    static const float quad[] = { -1,-1,0,1,  1,-1,0,1,  -1,1,0,1,  1,1,0,1 };
    unsigned ps = prog(FS_SIMPLE); ngl_glUseProgram(ps);
    ngl_glVertexAttribPointer(0, 4, GL_FLOAT, 0, 0, quad);
    ngl_stats b = ngl_get_stats(c);
    ngl_glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    s = ngl_get_stats(c);
    unsigned long long fr = s.fragments - b.fragments;
    check(fr == W * H, "quad fragments", fr, W * H);
    check(s.rect_frags - b.rect_frags == fr, "quad rect_frags", s.rect_frags - b.rect_frags, fr);
    check(s.simple_frags - b.simple_frags == fr, "quad simple_frags", s.simple_frags - b.simple_frags, fr);

    /* the same quad with a long shader: rect but not simple */
    unsigned pl = prog(FS_LONG); ngl_glUseProgram(pl);
    b = ngl_get_stats(c); ngl_glDrawArrays(GL_TRIANGLE_STRIP, 0, 4); s = ngl_get_stats(c);
    check(s.rect_frags - b.rect_frags == W * H, "long-FS rect_frags", s.rect_frags - b.rect_frags, W * H);
    check(s.simple_frags - b.simple_frags == 0, "long-FS simple_frags", s.simple_frags - b.simple_frags, 0);

    /* a rotated triangle and a perspective quad: not blitter work */
    ngl_glUseProgram(ps);
    static const float tri[] = { -0.9f,-0.5f,0,1,  0.8f,-0.9f,0,1,  0.1f,0.9f,0,1 };
    ngl_glVertexAttribPointer(0, 4, GL_FLOAT, 0, 0, tri);
    b = ngl_get_stats(c); ngl_glDrawArrays(GL_TRIANGLES, 0, 3); s = ngl_get_stats(c);
    check(s.fragments > b.fragments, "rotated tri drew", s.fragments - b.fragments, 1);
    check(s.rect_frags == b.rect_frags, "rotated tri rect_frags", s.rect_frags - b.rect_frags, 0);
    static const float persp[] = { -1,-1,0,1,  2,-2,0,2,  -1,1,0,1,  2,2,0,2 };
    ngl_glVertexAttribPointer(0, 4, GL_FLOAT, 0, 0, persp);
    b = ngl_get_stats(c); ngl_glDrawArrays(GL_TRIANGLE_STRIP, 0, 4); s = ngl_get_stats(c);
    check(s.rect_frags == b.rect_frags, "perspective quad rect_frags", s.rect_frags - b.rect_frags, 0);

    ngl_destroy(c);

    /* ngl_hw: drawables come from hw->alloc, glClear goes to hw->fill with the RGBA bytes
     * as one 32-bit value, a masked clear and a non-hw renderbuffer stay on the CPU */
    ngl_set_hw(&fake_hw);
    c = ngl_create(NULL); ngl_make_current(c);
    ngl_glGenFramebuffers(1, &fb); ngl_glBindFramebuffer(GL_FRAMEBUFFER, fb);
    ngl_glGenRenderbuffers(1, &rb); ngl_glBindRenderbuffer(GL_RENDERBUFFER, rb);
    check(ngl_rb_storage_drawable(c, W, H) == 1 && hw_allocs == 1, "drawable from hw alloc", hw_allocs, 1);
    ngl_glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb);
    ngl_glClearColor(1, 0, 0.5f, 1); ngl_glClear(GL_COLOR_BUFFER_BIT);
    int pw, ph; const uint8_t *px = ngl_rb_pixels(c, rb, &pw, &ph);
    check(hw_fills == 1 && hw_last == 0xff8000ffu, "clear via hw fill, value", hw_last, 0xff8000ffu);
    check(px && px[0] == 255 && px[1] == 0 && px[2] == 128 && px[3] == 255, "pixel bytes RGBA", px ? px[2] : 0, 128);
    ngl_glEnable(GL_SCISSOR_TEST); ngl_glScissor(3, 4, 10, 7); ngl_glClear(GL_COLOR_BUFFER_BIT); ngl_glDisable(GL_SCISSOR_TEST);
    check(hw_fills == 2 && hw_rect[0] == 3 && hw_rect[1] == 4 && hw_rect[2] == 13 && hw_rect[3] == 11, "scissored rect", hw_rect[2], 13);
    ngl_glColorMask(1, 1, 1, 0); ngl_glClear(GL_COLOR_BUFFER_BIT); ngl_glColorMask(1, 1, 1, 1);
    check(hw_fills == 2, "masked clear stays on CPU", hw_fills, 2);
    s = ngl_get_stats(c);
    check(s.hw_clear_px == W * H + 70, "hw_clear_px", s.hw_clear_px, W * H + 70);
    unsigned rb2; ngl_glGenRenderbuffers(1, &rb2); ngl_glBindRenderbuffer(GL_RENDERBUFFER, rb2);
    ngl_glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8_OES, W, H);
    ngl_glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb2);
    ngl_glClear(GL_COLOR_BUFFER_BIT);
    check(hw_allocs == 1 && hw_fills == 2, "plain renderbuffer stays on CPU", hw_fills, 2);
    ngl_glDeleteRenderbuffers(1, &rb);
    check(hw_releases == 1, "hw memory released", hw_releases, 1);
    ngl_destroy(c);
    ngl_set_hw(NULL);
    printf(failed ? "ngl_stats_test: %d FAILED\n" : "ngl_stats_test: all passed\n", failed);
    return failed != 0;
}
