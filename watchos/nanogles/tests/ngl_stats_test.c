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
    printf(failed ? "ngl_stats_test: %d FAILED\n" : "ngl_stats_test: all passed\n", failed);
    return failed != 0;
}
