/* ngl_ctex_test.c - the colour x texture fragment fast path (ngsl_match_ctex + the
 * branch in fragment()) writes exactly the bytes the VM path writes.
 * Scaled bilinear and nearest quads, rotated triangles, blending on and off, repeat
 * and clamp wrap, an incomplete texture, and shaders that must not match.
 * Build/run: tests/run-ngl-ctex-test.sh */
#include "ngl.h"
#include "ngsl.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GL_TRIANGLES 4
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
#define GL_NEAREST 0x2600
#define GL_LINEAR 0x2601
#define GL_REPEAT 0x2901
#define GL_CLAMP_TO_EDGE 0x812F
#define GL_LINEAR_MIPMAP_LINEAR 0x2703
#define GL_ONE 1
#define GL_ONE_MINUS_SRC_ALPHA 0x0303
#define GL_SRC_ALPHA 0x0302
#define GL_FRAGMENT_SHADER 0x8B30
#define GL_VERTEX_SHADER 0x8B31
#define GL_LINK_STATUS 0x8B82
#define GL_FRAMEBUFFER 0x8D40
#define GL_RENDERBUFFER 0x8D41
#define GL_RGBA8_OES 0x8058
#define GL_COLOR_ATTACHMENT0 0x8CE0

extern int ngl_ctex_disable;
#define W 240
#define H 240
static int failed;

static const char *VS = "attribute vec4 p; attribute vec2 t; attribute vec4 k; varying vec2 uv; varying vec4 col;"
                        "void main(){ gl_Position = p; uv = t; col = k; }";
static const char *FS_CT = "precision mediump float; uniform sampler2D s; varying vec2 uv; varying vec4 col;"
                           "void main(){ gl_FragColor = col * texture2D(s, uv); }";
static const char *FS_TC = "precision mediump float; uniform sampler2D s; varying vec2 uv; varying vec4 col;"
                           "void main(){ gl_FragColor = texture2D(s, uv) * col; }";
static const char *FS_NO = "precision mediump float; uniform sampler2D s; varying vec2 uv; varying vec4 col;"
                           "void main(){ gl_FragColor = col * texture2D(s, uv) + vec4(0.01); }";

static unsigned prog(const char *fs) {
    unsigned v = ngl_glCreateShader(GL_VERTEX_SHADER), f = ngl_glCreateShader(GL_FRAGMENT_SHADER);
    ngl_glShaderSource(v, 1, &VS, NULL); ngl_glCompileShader(v);
    ngl_glShaderSource(f, 1, &fs, NULL); ngl_glCompileShader(f);
    unsigned p = ngl_glCreateProgram();
    ngl_glAttachShader(p, v); ngl_glAttachShader(p, f);
    ngl_glBindAttribLocation(p, 0, "p"); ngl_glBindAttribLocation(p, 1, "t"); ngl_glBindAttribLocation(p, 2, "k");
    ngl_glLinkProgram(p);
    int ok = 0; ngl_glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) { printf("FAIL link\n"); failed++; }
    return p;
}
static unsigned rnd_state = 12345;
static unsigned rnd(void) { rnd_state = rnd_state * 1103515245u + 12345u; return rnd_state >> 8; }
static float frnd(float lo, float hi) { return lo + (hi - lo) * (float)(rnd() & 0xffff) / 65535.f; }

/* one scene: texture (w x h, filter, wrap), program, blend, n triangles; returns bytes */
static void scene(uint8_t *out, unsigned pr, int tw, int th, int filt, int wrap, int blend, int incomplete, unsigned seed) {
    rnd_state = seed;
    ngl_glClearColor(0.1f, 0.3f, 0.5f, 0.7f); ngl_glClear(GL_COLOR_BUFFER_BIT);
    unsigned tx; ngl_glGenTextures(1, &tx); ngl_glBindTexture(GL_TEXTURE_2D, tx);
    uint8_t *img = (uint8_t *)malloc((size_t)tw * th * 4);
    for (int i = 0; i < tw * th * 4; i++) img[i] = (uint8_t)rnd();
    ngl_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, tw, th, 0, GL_RGBA, GL_UNSIGNED_BYTE, img); free(img);
    ngl_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filt);
    ngl_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, incomplete ? GL_LINEAR_MIPMAP_LINEAR : filt);
    ngl_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap); ngl_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap);
    ngl_glUseProgram(pr); ngl_glUniform1i(ngl_glGetUniformLocation(pr, "s"), 0);
    if (blend) { ngl_glEnable(GL_BLEND); ngl_glBlendFunc(blend == 1 ? GL_ONE : GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA); } else ngl_glDisable(GL_BLEND);
    /* the face quad: 241x241 at (-2,-2), uv 0..1, then random triangles */
    float P[4 * 4] = { -1 - 4.f / W, -1 - 4.f / H, 0, 1,  -1 + 2 * 239.f / W, -1 - 4.f / H, 0, 1,
                       -1 - 4.f / W, -1 + 2 * 239.f / H, 0, 1,  -1 + 2 * 239.f / W, -1 + 2 * 239.f / H, 0, 1 };
    float T[4 * 2] = { 0, 0, 1, 0, 0, 1, 1, 1 };
    float K[4 * 4]; for (int i = 0; i < 16; i++) K[i] = frnd(0.2f, 1.f);
    ngl_glVertexAttribPointer(0, 4, GL_FLOAT, 0, 0, P); ngl_glVertexAttribPointer(1, 2, GL_FLOAT, 0, 0, T); ngl_glVertexAttribPointer(2, 4, GL_FLOAT, 0, 0, K);
    ngl_glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    for (int n = 0; n < 12; n++) {
        float p[12], t[6], k[12];
        for (int i = 0; i < 3; i++) { p[i * 4] = frnd(-1.2f, 1.2f); p[i * 4 + 1] = frnd(-1.2f, 1.2f); p[i * 4 + 2] = 0; p[i * 4 + 3] = frnd(0.5f, 2.f);
                                      p[i * 4] *= p[i * 4 + 3]; p[i * 4 + 1] *= p[i * 4 + 3];
                                      t[i * 2] = frnd(-0.5f, 1.5f); t[i * 2 + 1] = frnd(-0.5f, 1.5f); }
        for (int i = 0; i < 12; i++) k[i] = frnd(-0.1f, 1.2f);
        ngl_glVertexAttribPointer(0, 4, GL_FLOAT, 0, 0, p); ngl_glVertexAttribPointer(1, 2, GL_FLOAT, 0, 0, t); ngl_glVertexAttribPointer(2, 4, GL_FLOAT, 0, 0, k);
        ngl_glDrawArrays(GL_TRIANGLES, 0, 3);
    }
    ngl_glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, out);
    ngl_glDeleteTextures(1, &tx);
}

int main(void) {
    ngl_ctx *c = ngl_create(NULL); ngl_make_current(c);
    unsigned fb, rb;
    ngl_glGenFramebuffers(1, &fb); ngl_glBindFramebuffer(GL_FRAMEBUFFER, fb);
    ngl_glGenRenderbuffers(1, &rb); ngl_glBindRenderbuffer(GL_RENDERBUFFER, rb);
    ngl_glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8_OES, W, H);
    ngl_glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb);
    ngl_glViewport(0, 0, W, H);
    for (int a = 0; a < 3; a++) ngl_glEnableVertexAttribArray((unsigned)a);

    /* the matcher: both operand orders match, an extra add does not */
    const char *srcs[3] = { FS_CT, FS_TC, FS_NO }; int want[3] = { 1, 1, 0 };
    for (int i = 0; i < 3; i++) {
        ngsl_shader *s = ngsl_compile(NGSL_FRAGMENT, srcs[i]); ngsl_ctex m;
        int got = ngsl_match_ctex(s, &m);
        printf("%s match shader %d: %d\n", got == want[i] ? "ok  " : "FAIL", i, got); if (got != want[i]) failed++;
        ngsl_free(s);
    }

    unsigned pr[3] = { prog(FS_CT), prog(FS_TC), prog(FS_NO) };
    static uint8_t A[W * H * 4], B[W * H * 4];
    struct { int tw, th, filt, wrap, blend, inc; } cs[] = {
        { 314, 314, GL_LINEAR, GL_CLAMP_TO_EDGE, 0, 0 },   /* the measured face quad */
        { 314, 314, GL_LINEAR, GL_CLAMP_TO_EDGE, 1, 0 },
        { 64, 32, GL_LINEAR, GL_REPEAT, 2, 0 },
        { 50, 70, GL_NEAREST, GL_CLAMP_TO_EDGE, 0, 0 },
        { 64, 64, GL_LINEAR, GL_REPEAT, 1, 1 },             /* incomplete: samples (0,0,0,1) */
    };
    int ncase = (int)(sizeof cs / sizeof cs[0]);
    for (int p = 0; p < 3; p++) for (int i = 0; i < ncase; i++) {
        unsigned seed = 1000u + (unsigned)(p * 10 + i);
        ngl_ctex_disable = 1; scene(A, pr[p], cs[i].tw, cs[i].th, cs[i].filt, cs[i].wrap, cs[i].blend, cs[i].inc, seed);
        ngl_ctex_disable = 0; scene(B, pr[p], cs[i].tw, cs[i].th, cs[i].filt, cs[i].wrap, cs[i].blend, cs[i].inc, seed);
        long diff = 0, lit = 0; for (int k = 0; k < W * H * 4; k++) { diff += A[k] != B[k]; lit += A[k] != 0; }
        printf("%s program %d case %d: %ld bytes differ (%ld non-zero)\n", diff == 0 && lit > 0 ? "ok  " : "FAIL", p, i, diff, lit);
        if (diff || !lit) failed++;
    }
    printf("RESULT: %s (%d failed)\n", failed ? "FAIL" : "PASS", failed);
    return failed != 0;
}
