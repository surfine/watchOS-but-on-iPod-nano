/* ngl_diff.m — differential test: Apple's GLES2 (iOS Simulator) vs NanoGLES ngl.
 *
 * Every scene is written once against a function table and run twice, once on
 * the real EAGL/GLES2 stack and once on ngl. The two framebuffers and the GL
 * error streams are compared. Apple's implementation is the oracle.
 *
 * Optional argv[1..]: shader corpus files ("=== tag" separated, local only;
 * never committed) — each shader's compile status is compared, and adjacent
 * vertex+fragment pairs that link on Apple are rendered with deterministic
 * inputs and compared pixel by pixel.
 */
#import <OpenGLES/EAGL.h>
#import <OpenGLES/ES2/gl.h>
#import <OpenGLES/ES2/glext.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ngl.h"

typedef struct glt {
#define NGL_API(ret, name, args) ret(*name) args;
#include "ngl_api.inc"
#undef NGL_API
    const char *label;
} glt;
static glt AP, NG;

static void init_tables(void) {
#define NGL_API(ret, name, args) AP.name = (__typeof__(AP.name))(void *)name; NG.name = ngl_##name;
#include "ngl_api.inc"
#undef NGL_API
    AP.label = "apple";
    NG.label = "ngl";
}

#define W 64
#define H 64
static int g_fail, g_pass, g_info;

/* --------------------------------------------------------------- helpers */
typedef struct fbset { GLuint fb, crb, drb; } fbset;
static fbset fb_make(const glt *g, int depthstencil) {
    fbset f = { 0 };
    g->glGenFramebuffers(1, &f.fb);
    g->glBindFramebuffer(GL_FRAMEBUFFER, f.fb);
    g->glGenRenderbuffers(1, &f.crb);
    g->glBindRenderbuffer(GL_RENDERBUFFER, f.crb);
    g->glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8_OES, W, H);
    g->glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, f.crb);
    if (depthstencil) {
        g->glGenRenderbuffers(1, &f.drb);
        g->glBindRenderbuffer(GL_RENDERBUFFER, f.drb);
        g->glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8_OES, W, H);
        g->glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, f.drb);
        g->glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, GL_RENDERBUFFER, f.drb);
    }
    g->glViewport(0, 0, W, H);
    g->glClearColor(0, 0, 0, 0);
    g->glClearDepthf(1);
    g->glClearStencil(0);
    g->glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    return f;
}
static void fb_free(const glt *g, fbset *f) {
    g->glBindFramebuffer(GL_FRAMEBUFFER, 0);
    g->glDeleteFramebuffers(1, &f->fb);
    g->glDeleteRenderbuffers(1, &f->crb);
    if (f->drb) g->glDeleteRenderbuffers(1, &f->drb);
}
static GLuint shader(const glt *g, GLenum type, const char *src, int *ok, char *log, int logsz) {
    GLuint s = g->glCreateShader(type);
    g->glShaderSource(s, 1, &src, NULL);
    g->glCompileShader(s);
    GLint st = 0; g->glGetShaderiv(s, GL_COMPILE_STATUS, &st);
    *ok = st != 0;
    if (log) { log[0] = 0; g->glGetShaderInfoLog(s, logsz, NULL, log); }
    return s;
}
static GLuint program(const glt *g, const char *vs, const char *fs) {
    int ok1, ok2; char log[1024];
    GLuint v = shader(g, GL_VERTEX_SHADER, vs, &ok1, log, sizeof log);
    if (!ok1) fprintf(stderr, "[%s] VS compile failed: %s\n", g->label, log);
    GLuint f = shader(g, GL_FRAGMENT_SHADER, fs, &ok2, log, sizeof log);
    if (!ok2) fprintf(stderr, "[%s] FS compile failed: %s\n", g->label, log);
    GLuint p = g->glCreateProgram();
    g->glAttachShader(p, v); g->glAttachShader(p, f);
    g->glBindAttribLocation(p, 0, "aPos");
    g->glLinkProgram(p);
    GLint st = 0; g->glGetProgramiv(p, GL_LINK_STATUS, &st);
    if (!st) { g->glGetProgramInfoLog(p, sizeof log, NULL, log); fprintf(stderr, "[%s] link failed: %s\n", g->label, log); }
    g->glDeleteShader(v); g->glDeleteShader(f);
    g->glUseProgram(p);
    return p;
}

typedef struct shot { uint8_t px[W * H * 4]; GLenum errs[16]; int nerr; } shot;
static void grab(const glt *g, shot *s) {
    memset(s->px, 0xCD, sizeof s->px);
    g->glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, s->px);
    for (GLenum e; (e = g->glGetError()) != GL_NO_ERROR && s->nerr < 16;) s->errs[s->nerr++] = e;
}
static void note_err(const glt *g, shot *s) {
    for (GLenum e; (e = g->glGetError()) != GL_NO_ERROR && s->nerr < 16;) s->errs[s->nerr++] = e;
}
static void write_ppm(const char *dir, const char *name, const char *who, const uint8_t *px) {
    if (!dir) return;
    char path[1024]; snprintf(path, sizeof path, "%s/%s.%s.ppm", dir, name, who);
    FILE *f = fopen(path, "wb"); if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    for (int y = H - 1; y >= 0; y--) for (int x = 0; x < W; x++) fwrite(px + (y * W + x) * 4, 1, 3, f);
    fclose(f);
}
static const char *g_outdir;
/* tol: per-channel tolerance; maxbad: pixels allowed beyond tol */
static void compare(const char *name, shot *a, shot *b, int tol, int maxbad, int informational) {
    int bad = 0, maxd = 0, fx = -1, fy = -1;
    for (int i = 0; i < W * H; i++) {
        int d = 0;
        for (int k = 0; k < 4; k++) { int dd = abs((int)a->px[i * 4 + k] - (int)b->px[i * 4 + k]); if (dd > d) d = dd; }
        if (d > maxd) maxd = d;
        if (d > tol) { if (fx < 0) { fx = i % W; fy = i / W; } bad++; }
    }
    int errs_eq = a->nerr == b->nerr && !memcmp(a->errs, b->errs, sizeof(GLenum) * (size_t)a->nerr);
    int ok = bad <= maxbad && errs_eq;
    if (informational) { g_info++; printf("INFO %-28s bad=%d maxdiff=%d (known limitation, not gated)\n", name, bad, maxd); return; }
    if (ok) g_pass++; else g_fail++;
    printf("%s %-28s bad=%d/%d maxdiff=%d", ok ? "PASS" : "FAIL", name, bad, W * H, maxd);
    if (bad && fx >= 0) {
        const uint8_t *p = a->px + (fy * W + fx) * 4, *q = b->px + (fy * W + fx) * 4;
        printf(" first@(%d,%d) apple=%d,%d,%d,%d ngl=%d,%d,%d,%d", fx, fy, p[0], p[1], p[2], p[3], q[0], q[1], q[2], q[3]);
    }
    if (!errs_eq) {
        printf(" errors apple=[");
        for (int i = 0; i < a->nerr; i++) printf("%s0x%x", i ? "," : "", a->errs[i]);
        printf("] ngl=[");
        for (int i = 0; i < b->nerr; i++) printf("%s0x%x", i ? "," : "", b->errs[i]);
        printf("]");
    }
    printf("\n");
    if (!ok) { write_ppm(g_outdir, name, "apple", a->px); write_ppm(g_outdir, name, "ngl", b->px); }
}

/* ---------------------------------------------------------------- scenes */
static const char *VS_COL =
    "attribute vec4 aPos; attribute vec4 aCol; varying vec4 vCol;\n"
    "void main(){ vCol = aCol; gl_Position = aPos; }\n";
static const char *FS_COL =
    "precision mediump float; varying vec4 vCol; void main(){ gl_FragColor = vCol; }\n";

static void sc_clear(const glt *g, shot *s) {
    fbset f = fb_make(g, 1);
    g->glClearColor(0.2f, 0.4f, 0.6f, 0.8f);
    g->glClear(GL_COLOR_BUFFER_BIT);
    g->glEnable(GL_SCISSOR_TEST);
    g->glScissor(10, 5, 20, 30);
    g->glClearColor(1, 0, 0.5f, 1);
    g->glClear(GL_COLOR_BUFFER_BIT);
    g->glColorMask(GL_FALSE, GL_TRUE, GL_FALSE, GL_TRUE);
    g->glScissor(40, 40, 100, 100);
    g->glClearColor(0.1f, 0.9f, 0.9f, 0.3f);
    g->glClear(GL_COLOR_BUFFER_BIT);
    g->glColorMask(1, 1, 1, 1);
    g->glDisable(GL_SCISSOR_TEST);
    g->glClear(0x80000000u);  /* invalid bit: INVALID_VALUE */
    grab(g, s);
    fb_free(g, &f);
}

static void sc_tris(const glt *g, shot *s) {
    fbset f = fb_make(g, 0);
    GLuint p = program(g, VS_COL, FS_COL);
    GLint col = g->glGetAttribLocation(p, "aCol");
    /* a fan of thin triangles sharing a centre, plus a quad split on its diagonal
     * drawn with additive blending: a double-hit edge shows as brighter pixels */
    float pos[64 * 2], cols[64 * 4];
    int n = 0;
    pos[n * 2] = 0.1f; pos[n * 2 + 1] = 0.05f; cols[n * 4] = 1; cols[n * 4 + 1] = 1; cols[n * 4 + 2] = 1; cols[n * 4 + 3] = 1; n++;
    for (int i = 0; i <= 12; i++) {
        float a = i * 6.2831853f / 12;
        pos[n * 2] = 0.1f + 0.83f * cosf(a); pos[n * 2 + 1] = 0.05f + 0.77f * sinf(a);
        cols[n * 4] = (i % 3) == 0; cols[n * 4 + 1] = (i % 3) == 1; cols[n * 4 + 2] = (i % 3) == 2; cols[n * 4 + 3] = 1; n++;
    }
    g->glEnable(GL_BLEND);
    g->glBlendFunc(GL_ONE, GL_ONE);
    g->glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, pos);
    g->glEnableVertexAttribArray(0);
    g->glVertexAttribPointer((GLuint)col, 4, GL_FLOAT, GL_FALSE, 0, cols);
    g->glEnableVertexAttribArray((GLuint)col);
    for (int i = 0; i < n * 4; i++) cols[i] *= 0.5f;
    g->glDrawArrays(GL_TRIANGLE_FAN, 0, n);
    grab(g, s);
    g->glDeleteProgram(p);
    fb_free(g, &f);
}

static void sc_quad_edges(const glt *g, shot *s) {
    fbset f = fb_make(g, 0);
    GLuint p = program(g, VS_COL, FS_COL);
    GLint col = g->glGetAttribLocation(p, "aCol");
    /* pixel-exact quads whose edges land exactly on pixel centres */
    float pos[] = { -0.5f, -0.5f, 0.5f, -0.5f, -0.5f, 0.5f, 0.5f, 0.5f, -0.0625f, -1, 1, -1, -0.0625f, 0.25f, 1, 0.25f };
    g->glEnable(GL_BLEND);
    g->glBlendFunc(GL_ONE, GL_ONE);
    g->glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, pos);
    g->glEnableVertexAttribArray(0);
    g->glDisableVertexAttribArray((GLuint)col);
    g->glVertexAttrib4f((GLuint)col, 0.25f, 0.5f, 0.125f, 0.5f);
    g->glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    g->glDrawArrays(GL_TRIANGLE_STRIP, 4, 4);
    grab(g, s);
    g->glDeleteProgram(p);
    fb_free(g, &f);
}

static const char *VS_TEX =
    "attribute vec4 aPos; attribute vec2 aTc; varying vec2 vTc; uniform mat4 uM;\n"
    "void main(){ vTc = aTc; gl_Position = uM * aPos; }\n";
static const char *FS_TEX =
    "precision mediump float; varying vec2 vTc; uniform sampler2D uT; uniform vec4 uTint;\n"
    "void main(){ gl_FragColor = texture2D(uT, vTc) * uTint; }\n";

static void make_checker(const glt *g, GLuint t, int w, int h, GLenum fmt) {
    uint8_t img[16 * 16 * 4];
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        uint8_t *q = img + (y * w + x) * 4;
        q[0] = (uint8_t)(x * 255 / (w > 1 ? w - 1 : 1)); q[1] = (uint8_t)(y * 255 / (h > 1 ? h - 1 : 1));
        q[2] = ((x ^ y) & 1) ? 255 : 30; q[3] = (uint8_t)(128 + ((x + y) & 3) * 40);
    }
    g->glBindTexture(GL_TEXTURE_2D, t);
    g->glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    g->glTexImage2D(GL_TEXTURE_2D, 0, (GLint)fmt, w, h, 0, fmt, GL_UNSIGNED_BYTE, img);
}
static void draw_tex_quad(const glt *g, GLuint p, float x0, float y0, float x1, float y1, float t0, float t1) {
    float v[] = { x0, y0, t0, t0, x1, y0, t1, t0, x0, y1, t0, t1, x1, y1, t1, t1 };
    GLint tc = g->glGetAttribLocation(p, "aTc");
    g->glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 16, v);
    g->glEnableVertexAttribArray(0);
    g->glVertexAttribPointer((GLuint)tc, 2, GL_FLOAT, GL_FALSE, 16, v + 2);
    g->glEnableVertexAttribArray((GLuint)tc);
    g->glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}
static const float IDENT[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
static void sc_texture(const glt *g, shot *s, GLenum minf, GLenum magf, GLenum wrap, int tw, int th) {
    fbset f = fb_make(g, 0);
    GLuint p = program(g, VS_TEX, FS_TEX);
    g->glUniformMatrix4fv(g->glGetUniformLocation(p, "uM"), 1, GL_FALSE, IDENT);
    g->glUniform4f(g->glGetUniformLocation(p, "uTint"), 1, 1, 1, 1);
    g->glUniform1i(g->glGetUniformLocation(p, "uT"), 0);
    GLuint t; g->glGenTextures(1, &t);
    make_checker(g, t, tw, th, GL_RGBA);
    g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, (GLint)minf);
    g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (GLint)magf);
    g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, (GLint)wrap);
    g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, (GLint)wrap);
    draw_tex_quad(g, p, -0.9f, -0.9f, 0.9f, 0.9f, -0.35f, 1.4f);
    grab(g, s);
    g->glDeleteTextures(1, &t);
    g->glDeleteProgram(p);
    fb_free(g, &f);
}
static void sc_tex_nearest(const glt *g, shot *s) { sc_texture(g, s, GL_NEAREST, GL_NEAREST, GL_REPEAT, 8, 8); }
static void sc_tex_linear(const glt *g, shot *s) { sc_texture(g, s, GL_LINEAR, GL_LINEAR, GL_REPEAT, 8, 8); }
static void sc_tex_mirror(const glt *g, shot *s) { sc_texture(g, s, GL_LINEAR, GL_LINEAR, GL_MIRRORED_REPEAT, 4, 8); }
static void sc_tex_npot_clamp(const glt *g, shot *s) { sc_texture(g, s, GL_LINEAR, GL_LINEAR, GL_CLAMP_TO_EDGE, 5, 3); }
static void sc_tex_npot_repeat(const glt *g, shot *s) { sc_texture(g, s, GL_LINEAR, GL_LINEAR, GL_REPEAT, 5, 3); } /* incomplete */
static void sc_tex_incomplete_mip(const glt *g, shot *s) { sc_texture(g, s, GL_LINEAR_MIPMAP_LINEAR, GL_LINEAR, GL_REPEAT, 8, 8); }

static void sc_tex_formats(const glt *g, shot *s) {
    fbset f = fb_make(g, 0);
    GLuint p = program(g, VS_TEX, FS_TEX);
    g->glUniformMatrix4fv(g->glGetUniformLocation(p, "uM"), 1, GL_FALSE, IDENT);
    g->glUniform4f(g->glGetUniformLocation(p, "uTint"), 1, 1, 1, 1);
    GLuint t[6]; g->glGenTextures(6, t);
    GLenum fmts[5] = { GL_RGB, GL_LUMINANCE, GL_ALPHA, GL_LUMINANCE_ALPHA, GL_BGRA_EXT };
    for (int i = 0; i < 5; i++) {
        make_checker(g, t[i], 4, 4, fmts[i]);
        note_err(g, s);
        g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        float x0 = -1 + i * 0.4f;
        draw_tex_quad(g, p, x0, -1, x0 + 0.4f, 0, 0, 1);
    }
    /* packed 16-bit formats */
    uint16_t p565[4] = { 0xF800, 0x07E0, 0x001F, 0x8410 }, p4444[4] = { 0xF00F, 0x0F0F, 0x00FF, 0x8888 }, p5551[4] = { 0xF801, 0x07C1, 0x003F, 0x8420 };
    g->glPixelStorei(GL_UNPACK_ALIGNMENT, 2);
    g->glBindTexture(GL_TEXTURE_2D, t[5]);
    g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    g->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 2, 2, 0, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, p565);
    note_err(g, s);
    draw_tex_quad(g, p, -1, 0, -0.34f, 1, 0, 1);
    g->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0, GL_RGBA, GL_UNSIGNED_SHORT_4_4_4_4, p4444);
    draw_tex_quad(g, p, -0.34f, 0, 0.32f, 1, 0, 1);
    g->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0, GL_RGBA, GL_UNSIGNED_SHORT_5_5_5_1, p5551);
    g->glTexSubImage2D(GL_TEXTURE_2D, 0, 1, 1, 1, 1, GL_RGBA, GL_UNSIGNED_SHORT_5_5_5_1, p5551);
    draw_tex_quad(g, p, 0.32f, 0, 1, 1, 0, 1);
    g->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, p565); /* format mismatch */
    note_err(g, s);
    grab(g, s);
    g->glDeleteTextures(6, t);
    g->glDeleteProgram(p);
    fb_free(g, &f);
}

static void sc_blend(const glt *g, shot *s) {
    fbset f = fb_make(g, 0);
    GLuint p = program(g, VS_COL, FS_COL);
    GLint col = g->glGetAttribLocation(p, "aCol");
    g->glClearColor(0.3f, 0.6f, 0.2f, 0.7f);
    g->glClear(GL_COLOR_BUFFER_BIT);
    g->glEnable(GL_BLEND);
    g->glBlendColor(0.1f, 0.8f, 0.4f, 0.6f);
    struct { GLenum sr, dr, sa, da, eq, eqa; } modes[] = {
        { GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_FUNC_ADD, GL_FUNC_ADD },
        { GL_ONE, GL_ONE, GL_ONE, GL_ONE, GL_FUNC_ADD, GL_FUNC_ADD },
        { GL_DST_COLOR, GL_ZERO, GL_ZERO, GL_ONE, GL_FUNC_ADD, GL_FUNC_ADD },
        { GL_ONE, GL_ONE, GL_ONE, GL_ONE, GL_FUNC_SUBTRACT, GL_FUNC_REVERSE_SUBTRACT },
        { GL_CONSTANT_COLOR, GL_ONE_MINUS_CONSTANT_ALPHA, GL_SRC_ALPHA_SATURATE, GL_DST_ALPHA, GL_FUNC_ADD, GL_FUNC_ADD },
        { GL_ONE_MINUS_DST_ALPHA, GL_SRC_COLOR, GL_ONE, GL_ONE, GL_MIN_EXT, GL_MAX_EXT },
        { GL_ONE_MINUS_SRC_COLOR, GL_ONE_MINUS_DST_COLOR, GL_CONSTANT_ALPHA, GL_ONE_MINUS_CONSTANT_COLOR, GL_FUNC_REVERSE_SUBTRACT, GL_FUNC_ADD },
        { GL_SRC_ALPHA, GL_DST_ALPHA, GL_ONE, GL_ZERO, GL_FUNC_ADD, GL_FUNC_SUBTRACT },
    };
    for (int i = 0; i < 8; i++) {
        float x0 = -1 + (i % 4) * 0.5f, y0 = i < 4 ? -1 : 0;
        float pos[] = { x0, y0, x0 + 0.5f, y0, x0, y0 + 1, x0 + 0.5f, y0 + 1 };
        float cols[] = { 0.9f, 0.1f, 0.5f, 0.25f, 0.2f, 0.7f, 0.9f, 0.6f, 0.6f, 0.6f, 0.1f, 0.9f, 0.0f, 0.3f, 0.8f, 0.4f };
        g->glBlendFuncSeparate(modes[i].sr, modes[i].dr, modes[i].sa, modes[i].da);
        g->glBlendEquationSeparate(modes[i].eq, modes[i].eqa);
        g->glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, pos);
        g->glEnableVertexAttribArray(0);
        g->glVertexAttribPointer((GLuint)col, 4, GL_FLOAT, GL_FALSE, 0, cols);
        g->glEnableVertexAttribArray((GLuint)col);
        g->glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
    g->glBlendFunc(GL_ONE, GL_SRC_ALPHA_SATURATE);  /* invalid as dst */
    note_err(g, s);
    grab(g, s);
    g->glDeleteProgram(p);
    fb_free(g, &f);
}

static const char *VS_Z =
    "attribute vec4 aPos; attribute vec4 aCol; varying vec4 vCol;\n"
    "void main(){ vCol = aCol; gl_Position = aPos; }\n";
static void sc_depth_stencil(const glt *g, shot *s) {
    fbset f = fb_make(g, 1);
    GLuint p = program(g, VS_Z, FS_COL);
    GLint col = g->glGetAttribLocation(p, "aCol");
    float a[] = { -0.9f, -0.9f, -0.8f, 1, 0.9f, -0.6f, 0.9f, 1, -0.2f, 0.9f, 0.1f, 1 };
    float b[] = { -0.9f, 0.7f, 0.9f, 1, 0.8f, 0.8f, -0.9f, 1, 0.1f, -0.9f, 0.0f, 1 };
    float c[] = { -1, -1, 0.2f, 1, 1, -1, 0.2f, 1, -1, 1, 0.2f, 1, 1, 1, 0.2f, 1 };
    g->glEnable(GL_DEPTH_TEST);
    g->glDepthFunc(GL_LESS);
    g->glDisableVertexAttribArray((GLuint)col);
    g->glEnableVertexAttribArray(0);
    g->glVertexAttrib4f((GLuint)col, 1, 0, 0, 1);
    g->glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 0, a);
    g->glDrawArrays(GL_TRIANGLES, 0, 3);
    g->glVertexAttrib4f((GLuint)col, 0, 1, 0, 1);
    g->glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 0, b);
    g->glDrawArrays(GL_TRIANGLES, 0, 3);
    /* stencil: mark where depth < 0.2 plane fails, then colour only stencil==1 */
    g->glEnable(GL_STENCIL_TEST);
    g->glStencilFunc(GL_ALWAYS, 1, 0xff);
    g->glStencilOp(GL_KEEP, GL_REPLACE, GL_INCR);
    g->glDepthMask(GL_FALSE);
    g->glColorMask(0, 0, 0, 0);
    g->glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 0, c);
    g->glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    g->glColorMask(1, 1, 1, 1);
    g->glDisable(GL_DEPTH_TEST);
    g->glStencilFunc(GL_EQUAL, 1, 0xff);
    g->glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
    g->glVertexAttrib4f((GLuint)col, 0, 0, 1, 0.5f);
    g->glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    g->glStencilFunc(GL_EQUAL, 2, 0xff);
    g->glVertexAttrib4f((GLuint)col, 1, 1, 0, 1);
    float d[] = { -0.3f, -0.3f, 0, 1, 0.3f, -0.3f, 0, 1, -0.3f, 0.3f, 0, 1, 0.3f, 0.3f, 0, 1 };
    g->glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 0, d);
    g->glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    g->glDisable(GL_STENCIL_TEST);
    g->glDepthMask(GL_TRUE);
    grab(g, s);
    g->glDeleteProgram(p);
    fb_free(g, &f);
}

static void sc_indexed(const glt *g, shot *s) {
    fbset f = fb_make(g, 0);
    GLuint p = program(g, VS_COL, FS_COL);
    GLint col = g->glGetAttribLocation(p, "aCol");
    int16_t pos[9 * 2]; uint8_t cols[9 * 4];
    for (int j = 0; j < 3; j++) for (int i = 0; i < 3; i++) {
        int k = j * 3 + i;
        pos[k * 2] = (int16_t)((i - 1) * 30000 + (j == 1 ? 3000 : 0)); pos[k * 2 + 1] = (int16_t)((j - 1) * 30000);
        cols[k * 4] = (uint8_t)(i * 120); cols[k * 4 + 1] = (uint8_t)(j * 120); cols[k * 4 + 2] = (uint8_t)(255 - k * 25); cols[k * 4 + 3] = 255;
    }
    GLuint bufs[3]; g->glGenBuffers(3, bufs);
    g->glBindBuffer(GL_ARRAY_BUFFER, bufs[0]);
    g->glBufferData(GL_ARRAY_BUFFER, sizeof pos, pos, GL_STATIC_DRAW);
    g->glVertexAttribPointer(0, 2, GL_SHORT, GL_TRUE, 0, (void *)0);
    g->glEnableVertexAttribArray(0);
    g->glBindBuffer(GL_ARRAY_BUFFER, bufs[1]);
    g->glBufferData(GL_ARRAY_BUFFER, sizeof cols, NULL, GL_DYNAMIC_DRAW);
    g->glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof cols, cols);
    g->glVertexAttribPointer((GLuint)col, 4, GL_UNSIGNED_BYTE, GL_TRUE, 0, (void *)0);
    g->glEnableVertexAttribArray((GLuint)col);
    uint16_t idx16[] = { 0, 1, 3, 4, 6, 7 };
    uint8_t idx8[] = { 4, 1, 2, 5 };
    uint32_t idx32[] = { 4, 5, 8, 7 };
    g->glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, bufs[2]);
    g->glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof idx16, idx16, GL_STATIC_DRAW);
    g->glDrawElements(GL_TRIANGLE_STRIP, 6, GL_UNSIGNED_SHORT, (void *)0);
    g->glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    g->glDrawElements(GL_TRIANGLE_FAN, 4, GL_UNSIGNED_BYTE, idx8);
    g->glDrawElements(GL_TRIANGLE_FAN, 4, GL_UNSIGNED_INT, idx32);
    g->glDrawElements(GL_TRIANGLES, 3, GL_FLOAT, idx8);  /* INVALID_ENUM */
    note_err(g, s);
    g->glBindBuffer(GL_ARRAY_BUFFER, 0);
    grab(g, s);
    g->glDeleteBuffers(3, bufs);
    g->glDeleteProgram(p);
    fb_free(g, &f);
}

static const char *VS_CUBE =
    "attribute vec4 aPos; varying vec3 vDir;\n"
    "void main(){ vDir = vec3(aPos.x, aPos.y, 0.6) ; gl_Position = aPos; }\n";
static const char *FS_CUBE =
    "precision mediump float; varying vec3 vDir; uniform samplerCube uC; uniform mat3 uR;\n"
    "void main(){ gl_FragColor = textureCube(uC, uR * vDir); }\n";
static void sc_cube(const glt *g, shot *s) {
    fbset f = fb_make(g, 0);
    GLuint p = program(g, VS_CUBE, FS_CUBE);
    float r[9] = { 0.36f, 0.48f, -0.8f, -0.8f, 0.6f, 0, 0.48f, 0.64f, 0.6f };
    g->glUniformMatrix3fv(g->glGetUniformLocation(p, "uR"), 1, GL_FALSE, r);
    GLuint t; g->glGenTextures(1, &t);
    g->glActiveTexture(GL_TEXTURE3);
    g->glBindTexture(GL_TEXTURE_CUBE_MAP, t);
    g->glUniform1i(g->glGetUniformLocation(p, "uC"), 3);
    for (int face = 0; face < 6; face++) {
        uint8_t img[4 * 4 * 4];
        for (int i = 0; i < 16; i++) {
            img[i * 4] = (uint8_t)(face * 40 + (i & 3) * 10); img[i * 4 + 1] = (uint8_t)((i >> 2) * 60);
            img[i * 4 + 2] = (uint8_t)(255 - face * 40); img[i * 4 + 3] = 255;
        }
        g->glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + (GLenum)face, 0, GL_RGBA, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    }
    g->glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    g->glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    g->glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    g->glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    float pos[] = { -1, -1, 1, -1, -1, 1, 1, 1 };
    g->glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, pos);
    g->glEnableVertexAttribArray(0);
    g->glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    g->glActiveTexture(GL_TEXTURE0);
    grab(g, s);
    g->glDeleteTextures(1, &t);
    g->glDeleteProgram(p);
    fb_free(g, &f);
}

static const char *VS_U =
    "attribute vec4 aPos; varying vec2 vP; uniform vec2 uOff[3]; uniform int uSel;\n"
    "void main(){ vP = aPos.xy; vec2 o = uOff[0]; if (uSel == 1) o = uOff[1]; gl_Position = vec4(aPos.xy + o, 0.0, 1.0); }\n";
static const char *FS_U =
    "precision mediump float; varying vec2 vP; uniform vec4 uCol[2]; uniform bool uFlip; uniform ivec2 uI;\n"
    "float ring(vec2 p, float r){ return smoothstep(r - 0.1, r, length(p)) * (1.0 - smoothstep(r, r + 0.1, length(p))); }\n"
    "void main(){\n"
    "  if (vP.x > 0.7 && vP.y > 0.7) discard;\n"
    "  float acc = 0.0;\n"
    "  for (int i = 0; i < 4; i++) acc += ring(vP, 0.2 + float(i) * 0.2);\n"
    "  vec4 c = mix(uCol[0], uCol[1], clamp(acc, 0.0, 1.0));\n"
    "  if (uFlip) c = c.bgra;\n"
    "  c.rg *= float(uI.x) / float(uI.y);\n"
    "  gl_FragColor = c;\n"
    "}\n";
static void sc_uniforms(const glt *g, shot *s) {
    fbset f = fb_make(g, 0);
    GLuint p = program(g, VS_U, FS_U);
    float off[6] = { 0.05f, -0.03f, 0.5f, 0.5f, 9, 9 };
    g->glUniform2fv(g->glGetUniformLocation(p, "uOff"), 3, off);
    g->glUniform1i(g->glGetUniformLocation(p, "uSel"), 0);
    float cols[8] = { 0.1f, 0.2f, 0.9f, 1, 1, 0.8f, 0.1f, 1 };
    g->glUniform4fv(g->glGetUniformLocation(p, "uCol"), 1, cols);
    g->glUniform4fv(g->glGetUniformLocation(p, "uCol[1]"), 1, cols + 4);
    g->glUniform1i(g->glGetUniformLocation(p, "uFlip"), 1);
    g->glUniform2i(g->glGetUniformLocation(p, "uI"), 3, 4);
    g->glUniform1f(g->glGetUniformLocation(p, "uSel"), 1.0f);   /* type mismatch: INVALID_OPERATION */
    note_err(g, s);
    float pos[] = { -1, -1, 1, -1, -1, 1, 1, 1 };
    g->glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, pos);
    g->glEnableVertexAttribArray(0);
    g->glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    grab(g, s);
    g->glDeleteProgram(p);
    fb_free(g, &f);
}

static const char *FS_FACE =
    "precision mediump float; varying vec4 vCol;\n"
    "void main(){ gl_FragColor = gl_FrontFacing ? vCol : vec4(1.0, 0.0, 1.0, 1.0) * fract(gl_FragCoord.x / 8.0); }\n";
static void sc_cull(const glt *g, shot *s) {
    fbset f = fb_make(g, 0);
    GLuint p = program(g, VS_COL, FS_FACE);
    GLint col = g->glGetAttribLocation(p, "aCol");
    float pos[] = { -1, -1, 0, -1, -1, 0, /* ccw */ 0.1f, 0.1f, 0.1f, 1, 1, 0.1f /* cw */, 0.1f, -1, 1, -1, 0.1f, -0.1f /* ccw */, -1, 0.1f, -1, 1, -0.1f, 0.1f /* cw */ };
    g->glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, pos);
    g->glEnableVertexAttribArray(0);
    g->glDisableVertexAttribArray((GLuint)col);
    g->glVertexAttrib4f((GLuint)col, 0.2f, 0.9f, 0.3f, 1);
    g->glDrawArrays(GL_TRIANGLES, 0, 6);
    g->glEnable(GL_CULL_FACE);
    g->glFrontFace(GL_CW);
    g->glCullFace(GL_BACK);
    g->glDrawArrays(GL_TRIANGLES, 6, 6);
    g->glDisable(GL_CULL_FACE);
    g->glFrontFace(GL_CCW);
    grab(g, s);
    g->glDeleteProgram(p);
    fb_free(g, &f);
}

static const char *VS_PERSP =
    "attribute vec4 aPos; attribute vec2 aTc; varying vec2 vTc; uniform mat4 uM;\n"
    "void main(){ vTc = aTc; gl_Position = uM * aPos; }\n";
static void sc_perspective_clip(const glt *g, shot *s) {
    fbset f = fb_make(g, 1);
    GLuint p = program(g, VS_PERSP, FS_TEX);
    /* perspective projection, near 0.5 far 4, the quad crosses the near plane */
    float n = 0.5f, fa = 4.f;
    float M[16] = { 1.2f, 0, 0, 0, 0, 1.2f, 0, 0, 0, 0, -(fa + n) / (fa - n), -1, 0, 0, -2 * fa * n / (fa - n), 0 };
    g->glUniformMatrix4fv(g->glGetUniformLocation(p, "uM"), 1, GL_FALSE, M);
    g->glUniform4f(g->glGetUniformLocation(p, "uTint"), 1, 1, 1, 1);
    g->glUniform1i(g->glGetUniformLocation(p, "uT"), 0);
    GLuint t; g->glGenTextures(1, &t);
    make_checker(g, t, 8, 8, GL_RGBA);
    g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    float v[] = { -1.5f, -0.6f, 0.2f, 1, 0, 0, 1.5f, -0.6f, 0.2f, 1, 3, 0, -1.5f, -0.6f, -3.5f, 1, 0, 3, 1.5f, -0.6f, -3.5f, 1, 3, 3 };
    GLint tc = g->glGetAttribLocation(p, "aTc");
    g->glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 24, v);
    g->glEnableVertexAttribArray(0);
    g->glVertexAttribPointer((GLuint)tc, 2, GL_FLOAT, GL_FALSE, 24, v + 4);
    g->glEnableVertexAttribArray((GLuint)tc);
    g->glEnable(GL_DEPTH_TEST);
    g->glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    g->glDisable(GL_DEPTH_TEST);
    grab(g, s);
    g->glDeleteTextures(1, &t);
    g->glDeleteProgram(p);
    fb_free(g, &f);
}

/* render to texture, then sample it; also CopyTexSubImage and ReadPixels BGRA */
static void sc_rtt(const glt *g, shot *s) {
    GLuint t, fb; g->glGenTextures(1, &t); g->glGenFramebuffers(1, &fb);
    g->glBindTexture(GL_TEXTURE_2D, t);
    g->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 16, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    g->glBindFramebuffer(GL_FRAMEBUFFER, fb);
    g->glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t, 0);
    GLenum st = g->glCheckFramebufferStatus(GL_FRAMEBUFFER);
    g->glViewport(0, 0, 16, 16);
    g->glClearColor(0.1f, 0.2f, 0.3f, 1);
    g->glClear(GL_COLOR_BUFFER_BIT);
    GLuint p = program(g, VS_COL, FS_COL);
    GLint col = g->glGetAttribLocation(p, "aCol");
    float tri[] = { -1, -1, 1, -1, -1, 1 };
    g->glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, tri);
    g->glEnableVertexAttribArray(0);
    g->glDisableVertexAttribArray((GLuint)col);
    g->glVertexAttrib4f((GLuint)col, 1, 0.5f, 0, 1);
    g->glDrawArrays(GL_TRIANGLES, 0, 3);
    uint8_t bgra[4] = { 0 };
    g->glReadPixels(2, 2, 1, 1, GL_BGRA_EXT, GL_UNSIGNED_BYTE, bgra);
    g->glDeleteProgram(p);
    fbset f = fb_make(g, 0);
    GLuint q = program(g, VS_TEX, FS_TEX);
    g->glUniformMatrix4fv(g->glGetUniformLocation(q, "uM"), 1, GL_FALSE, IDENT);
    g->glUniform4f(g->glGetUniformLocation(q, "uTint"), (float)bgra[0] / 255.f, 1, (float)bgra[2] / 255.f, 1);
    g->glBindTexture(GL_TEXTURE_2D, t);
    draw_tex_quad(g, q, -1, -1, 0, 0, 0, 1);
    g->glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 8, 8, 8, 8);
    draw_tex_quad(g, q, 0, 0, 1, 1, 0, 1);
    if (st != GL_FRAMEBUFFER_COMPLETE) g->glClearColor(1, 0, 0, 1), g->glClear(GL_COLOR_BUFFER_BIT);
    grab(g, s);
    g->glDeleteProgram(q);
    g->glDeleteFramebuffers(1, &fb);
    g->glDeleteTextures(1, &t);
    fb_free(g, &f);
}

static void sc_mipmap_minify(const glt *g, shot *s) {
    fbset f = fb_make(g, 0);
    GLuint p = program(g, VS_TEX, FS_TEX);
    g->glUniformMatrix4fv(g->glGetUniformLocation(p, "uM"), 1, GL_FALSE, IDENT);
    g->glUniform4f(g->glGetUniformLocation(p, "uTint"), 1, 1, 1, 1);
    GLuint t; g->glGenTextures(1, &t);
    make_checker(g, t, 16, 16, GL_RGBA);
    g->glGenerateMipmap(GL_TEXTURE_2D);
    g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    draw_tex_quad(g, p, -1, -1, -0.5f, -0.5f, 0, 4);
    grab(g, s);
    g->glDeleteTextures(1, &t);
    g->glDeleteProgram(p);
    fb_free(g, &f);
}

/* API-state probe: draws nothing, encodes query results into pixels */
static void sc_queries(const glt *g, shot *s) {
    fbset f = fb_make(g, 1);
    GLint v[4] = { 0 }; GLfloat fv[4] = { 0 }; GLboolean bv[4] = { 0 };
    uint8_t *o = s->px; int k = 0;
    memset(s->px, 0, sizeof s->px);
#define PUT(x) do { int _v = (int)(x); o[k++] = (uint8_t)_v; o[k++] = (uint8_t)(_v >> 8); o[k++] = (uint8_t)(_v >> 16); o[k++] = (uint8_t)(_v >> 24); } while (0)
    g->glGetIntegerv(GL_VIEWPORT, v); PUT(v[0]); PUT(v[2]); PUT(v[3]);
    g->glGetIntegerv(GL_FRAMEBUFFER_BINDING, v); PUT(v[0] != 0);
    g->glGetIntegerv(GL_DEPTH_FUNC, v); PUT(v[0]);
    g->glGetIntegerv(GL_BLEND_SRC_RGB, v); PUT(v[0]);
    g->glGetIntegerv(GL_STENCIL_WRITEMASK, v); PUT(v[0]);
    g->glGetIntegerv(GL_ACTIVE_TEXTURE, v); PUT(v[0]);
    g->glGetIntegerv(GL_UNPACK_ALIGNMENT, v); PUT(v[0]);
    g->glGetIntegerv(GL_RED_BITS, v); PUT(v[0]);
    g->glGetIntegerv(GL_STENCIL_BITS, v); PUT(v[0]);
    g->glGetFloatv(GL_COLOR_CLEAR_VALUE, fv); PUT(fv[3] * 1000);
    g->glGetBooleanv(GL_DEPTH_WRITEMASK, bv); PUT(bv[0]);
    g->glGetIntegerv(GL_IMPLEMENTATION_COLOR_READ_FORMAT, v); PUT(v[0]);
    PUT(g->glIsEnabled(GL_DITHER));
    PUT(g->glCheckFramebufferStatus(GL_FRAMEBUFFER));
    GLuint b; g->glGenBuffers(1, &b); PUT(g->glIsBuffer(b)); g->glBindBuffer(GL_ARRAY_BUFFER, b); PUT(g->glIsBuffer(b));
    g->glBufferData(GL_ARRAY_BUFFER, 40, NULL, GL_STREAM_DRAW);
    g->glGetBufferParameteriv(GL_ARRAY_BUFFER, GL_BUFFER_SIZE, v); PUT(v[0]);
    uint8_t *m = (uint8_t *)g->glMapBufferOES(GL_ARRAY_BUFFER, GL_WRITE_ONLY_OES); PUT(m != NULL);
    if (m) m[0] = 7;
    PUT(g->glUnmapBufferOES(GL_ARRAY_BUFFER));
    g->glDeleteBuffers(1, &b); PUT(g->glIsBuffer(b));
    GLuint sh = g->glCreateShader(GL_FRAGMENT_SHADER);
    const char *bad = "void main(){ gl_FragColor = vec4(1.0) + undefinedThing; }";
    g->glShaderSource(sh, 1, &bad, NULL); g->glCompileShader(sh);
    g->glGetShaderiv(sh, GL_COMPILE_STATUS, v); PUT(v[0]);
    g->glGetShaderiv(sh, GL_INFO_LOG_LENGTH, v); PUT(v[0] > 1);
    g->glGetShaderiv(sh, GL_SHADER_TYPE, v); PUT(v[0]);
    g->glDeleteShader(sh); PUT(g->glIsShader(sh));
    GLuint pr = g->glCreateProgram(); g->glLinkProgram(pr);
    g->glGetProgramiv(pr, GL_LINK_STATUS, v); PUT(v[0]);
    g->glUseProgram(pr);   /* INVALID_OPERATION: not linked */
    note_err(g, s);
    g->glDeleteProgram(pr);
    GLuint vao; g->glGenVertexArraysOES(1, &vao); g->glBindVertexArrayOES(vao); PUT(g->glIsVertexArrayOES(vao));
    g->glGetIntegerv(GL_VERTEX_ARRAY_BINDING_OES, v); PUT(v[0] == (GLint)vao);
    g->glBindVertexArrayOES(0); g->glDeleteVertexArraysOES(1, &vao);
    GLsync sy = g->glFenceSyncAPPLE(GL_SYNC_GPU_COMMANDS_COMPLETE_APPLE, 0);
    GLenum w = g->glClientWaitSyncAPPLE(sy, GL_SYNC_FLUSH_COMMANDS_BIT_APPLE, 1000000);
    PUT(w == GL_ALREADY_SIGNALED_APPLE || w == GL_CONDITION_SATISFIED_APPLE);
    g->glDeleteSyncAPPLE(sy);
    g->glEnable(0x1234); /* INVALID_ENUM */
    note_err(g, s);
    GLenum att = GL_DEPTH_ATTACHMENT; g->glDiscardFramebufferEXT(GL_FRAMEBUFFER, 1, &att);
    GLint prec[2], pbits; g->glGetShaderPrecisionFormat(GL_FRAGMENT_SHADER, GL_HIGH_FLOAT, prec, &pbits); PUT(pbits >= 16);
#undef PUT
    note_err(g, s);
    fb_free(g, &f);
}

/* NGL_BENCH=K: re-run every ngl scene K more times, time only ngl's draw calls,
 * and print an FNV-1a hash of ngl's own pixels per scene. The hashes are the
 * bit-exactness oracle for interpreter/rasterizer speed-ups (ngl vs old ngl). */
#include <mach/mach_time.h>
static int g_bench;
static double g_draw_ns;
static void (*g_ngl_da)(GLenum, GLint, GLsizei);
static void (*g_ngl_de)(GLenum, GLsizei, GLenum, const void *);
static double now_ns(void) { static mach_timebase_info_data_t tb; if (!tb.denom) mach_timebase_info(&tb); return (double)mach_absolute_time() * tb.numer / tb.denom; }
static void timed_da(GLenum m, GLint f, GLsizei c) { double t = now_ns(); g_ngl_da(m, f, c); g_draw_ns += now_ns() - t; }
static void timed_de(GLenum m, GLsizei c, GLenum t2, const void *i) { double t = now_ns(); g_ngl_de(m, c, t2, i); g_draw_ns += now_ns() - t; }
static unsigned fnv(const uint8_t *p, size_t n) { unsigned h = 2166136261u; for (size_t i = 0; i < n; i++) { h ^= p[i]; h *= 16777619u; } return h; }

typedef void (*scene_fn)(const glt *, shot *);
static void run_scene(const char *name, scene_fn fn, int tol, int maxbad, int informational, EAGLContext *ectx, ngl_ctx *nctx) {
    static shot a, b;
    memset(&a, 0, sizeof a); memset(&b, 0, sizeof b);
    [EAGLContext setCurrentContext:ectx];
    while (glGetError()) {}
    fn(&AP, &a);
    ngl_make_current(nctx);
    while (ngl_glGetError()) {}
    fn(&NG, &b);
    compare(name, &a, &b, tol, maxbad, informational);
    if (g_bench) {
        printf("ngl-hash %08x %s\n", fnv(b.px, sizeof b.px), name);
        for (int k = 0; k < g_bench; k++) fn(&NG, &b);
    }
}

/* ------------------------------------------------------------- corpus */
typedef struct cshd { char tag[32]; char *src; int stage; int ok_a, ok_n; } cshd;
static int load_corpus(const char *path, cshd *out, int max) {
    FILE *f = fopen(path, "rb"); if (!f) return 0;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    char *buf = (char *)malloc((size_t)n + 1); fread(buf, 1, (size_t)n, f); buf[n] = 0; fclose(f);
    int cnt = 0; char *p = buf;
    while ((p = strstr(p, "=== ")) && cnt < max) {
        char *eol = strchr(p, '\n'); if (!eol) break;
        cshd *c = &out[cnt];
        int tl = (int)(eol - p - 4); if (tl > 31) tl = 31;
        memcpy(c->tag, p + 4, (size_t)tl); c->tag[tl] = 0;
        char *start = eol + 1, *end = strstr(start, "\n=== ");
        size_t len = end ? (size_t)(end - start) : strlen(start);
        c->src = (char *)malloc(len + 1); memcpy(c->src, start, len); c->src[len] = 0;
        c->stage = strstr(c->src, "gl_Position") ? 0 : 1;
        cnt++;
        p = end ? end + 1 : start + len;
    }
    return cnt;
}
static const char *PRELUDE = "#extension GL_OES_standard_derivatives : enable\nprecision highp float;\nprecision highp int;\nprecision lowp sampler2D;\nprecision lowp samplerCube;\n#line 0\n";
/* skip SpriteKit snippet sources that are not standalone shaders */
static int standalone(const char *s) { return strstr(s, "void main") != NULL; }

static GLuint mk_tex2d(const glt *g, int seed) {
    GLuint t; g->glGenTextures(1, &t); g->glBindTexture(GL_TEXTURE_2D, t);
    uint8_t img[8 * 8 * 4];
    for (int i = 0; i < 64; i++) for (int k = 0; k < 4; k++) img[i * 4 + k] = (uint8_t)((i * 37 + k * 71 + seed * 13) & 255);
    g->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 8, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    return t;
}
static GLuint mk_cube(const glt *g, int seed) {
    GLuint t; g->glGenTextures(1, &t); g->glBindTexture(GL_TEXTURE_CUBE_MAP, t);
    for (int f = 0; f < 6; f++) {
        uint8_t img[4 * 4 * 4];
        for (int i = 0; i < 16; i++) for (int k = 0; k < 4; k++) img[i * 4 + k] = (uint8_t)((i * 29 + k * 53 + f * 41 + seed * 7) & 255);
        g->glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + (GLenum)f, 0, GL_RGBA, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    }
    g->glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    g->glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    return t;
}

static const char *g_pair_vs, *g_pair_fs;
static void sc_pair(const glt *g, shot *s) {
    fbset f = fb_make(g, 1);
    int ok1, ok2;
    GLuint v = shader(g, GL_VERTEX_SHADER, g_pair_vs, &ok1, NULL, 0);
    GLuint fr = shader(g, GL_FRAGMENT_SHADER, g_pair_fs, &ok2, NULL, 0);
    GLuint p = g->glCreateProgram();
    g->glAttachShader(p, v); g->glAttachShader(p, fr);
    g->glLinkProgram(p);
    g->glUseProgram(p);
    GLint na = 0, nu = 0;
    g->glGetProgramiv(p, GL_ACTIVE_ATTRIBUTES, &na);
    g->glGetProgramiv(p, GL_ACTIVE_UNIFORMS, &nu);
    /* 12x12 grid; every attribute gets a deterministic function of the grid position */
    enum { N = 12 };
    static float attr[16][N * N][4];
    static uint16_t idx[(N - 1) * (N - 1) * 6];
    int ni = 0;
    for (int j = 0; j + 1 < N; j++) for (int i = 0; i + 1 < N; i++) {
        uint16_t a = (uint16_t)(j * N + i);
        idx[ni++] = a; idx[ni++] = a + 1; idx[ni++] = a + N; idx[ni++] = a + 1; idx[ni++] = a + N + 1; idx[ni++] = a + N;
    }
    /* sort attribute names so both implementations get the same data per name */
    for (int k = 0; k < na; k++) {
        char name[64]; GLint sz; GLenum ty;
        g->glGetActiveAttrib(p, (GLuint)k, sizeof name, NULL, &sz, &ty, name);
        GLint loc = g->glGetAttribLocation(p, name);
        unsigned h = 0; for (char *c = name; *c; c++) h = h * 31 + (unsigned char)*c;
        for (int j = 0; j < N; j++) for (int i = 0; i < N; i++) {
            float x = i / (float)(N - 1) * 1.8f - 0.9f, y = j / (float)(N - 1) * 1.8f - 0.9f;
            float *a = attr[k][j * N + i];
            if (strstr(name, "osition") || strstr(name, "Pos") || h % 3 == 0) { a[0] = x; a[1] = y; a[2] = 0.3f * x * y; a[3] = 1; }
            else { a[0] = 0.5f + 0.5f * x; a[1] = 0.5f - 0.5f * y; a[2] = 0.25f + (float)(h % 7) * 0.1f; a[3] = 1; }
        }
        if (loc >= 0) {
            g->glVertexAttribPointer((GLuint)loc, 4, GL_FLOAT, GL_FALSE, 0, attr[k]);
            g->glEnableVertexAttribArray((GLuint)loc);
        }
    }
    GLuint texs[8]; int ntex = 0;
    for (int k = 0; k < nu; k++) {
        char name[64]; GLint sz; GLenum ty;
        g->glGetActiveUniform(p, (GLuint)k, sizeof name, NULL, &sz, &ty, name);
        char *br = strchr(name, '['); if (br) *br = 0;
        GLint loc = g->glGetUniformLocation(p, name);
        unsigned h = 0; for (char *c = name; *c; c++) h = h * 31 + (unsigned char)*c;
        float vals[16 * 16];
        for (int e = 0; e < 16 * 16; e++) vals[e] = 0.2f + 0.6f * (float)((h + (unsigned)e * 7) % 11) / 10.f;
        int iv[16]; for (int e = 0; e < 16; e++) iv[e] = (int)((h + (unsigned)e) % 3);
        switch (ty) {
        case GL_FLOAT: g->glUniform1fv(loc, sz, vals); break;
        case GL_FLOAT_VEC2: g->glUniform2fv(loc, sz, vals); break;
        case GL_FLOAT_VEC3: {
            /* direction-like vectors: normalised */
            for (int e = 0; e < sz; e++) { float *q = vals + e * 3, l = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]); q[0] /= l; q[1] /= l; q[2] /= l; }
            g->glUniform3fv(loc, sz, vals); break;
        }
        case GL_FLOAT_VEC4: g->glUniform4fv(loc, sz, vals); break;
        case GL_INT: case GL_BOOL: g->glUniform1iv(loc, sz, iv); break;
        case GL_FLOAT_MAT2: { float m[4] = { 1, 0, 0, 1 }; g->glUniformMatrix2fv(loc, 1, GL_FALSE, m); break; }
        case GL_FLOAT_MAT3: { float m[9] = { 0.8f, 0.6f, 0, -0.6f, 0.8f, 0, 0, 0, 1 }; g->glUniformMatrix3fv(loc, 1, GL_FALSE, m); break; }
        case GL_FLOAT_MAT4: g->glUniformMatrix4fv(loc, 1, GL_FALSE, IDENT); break;
        case GL_SAMPLER_2D: case GL_SAMPLER_CUBE:
            if (ntex < 8) {
                g->glActiveTexture(GL_TEXTURE0 + (GLenum)ntex);
                texs[ntex] = ty == GL_SAMPLER_2D ? mk_tex2d(g, (int)h) : mk_cube(g, (int)h);
                g->glUniform1i(loc, ntex);
                ntex++;
            }
            break;
        default: break;
        }
    }
    g->glActiveTexture(GL_TEXTURE0);
    g->glEnable(GL_BLEND);
    g->glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    g->glDrawElements(GL_TRIANGLES, ni, GL_UNSIGNED_SHORT, idx);
    g->glDisable(GL_BLEND);
    grab(g, s);
    for (int k = 0; k < 16; k++) g->glDisableVertexAttribArray((GLuint)k);
    g->glDeleteTextures(ntex, texs);
    g->glDeleteProgram(p); g->glDeleteShader(v); g->glDeleteShader(fr);
    fb_free(g, &f);
}

static void run_corpus(const char *path, EAGLContext *ectx, ngl_ctx *nctx) {
    static cshd sh[512];
    int n = load_corpus(path, sh, 512);
    int agree = 0, disagree = 0, skipped = 0;
    char la[2048], ln[2048];
    for (int i = 0; i < n; i++) {
        if (!standalone(sh[i].src)) { skipped++; continue; }
        size_t L = strlen(PRELUDE) + strlen(sh[i].src) + 1;
        char *full = (char *)malloc(L); strcpy(full, PRELUDE); strcat(full, sh[i].src);
        free(sh[i].src); sh[i].src = full;
        GLenum type = sh[i].stage ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER;
        [EAGLContext setCurrentContext:ectx];
        GLuint a = shader(&AP, type, full, &sh[i].ok_a, la, sizeof la); glDeleteShader(a);
        ngl_make_current(nctx);
        GLuint b = shader(&NG, type, full, &sh[i].ok_n, ln, sizeof ln); ngl_glDeleteShader(b);
        if (sh[i].ok_a == sh[i].ok_n) agree++;
        else { disagree++; printf("FAIL corpus %s %s apple=%d ngl=%d\n  apple: %s\n  ngl: %s\n", path, sh[i].tag, sh[i].ok_a, sh[i].ok_n, la, ln); }
    }
    if (disagree) g_fail++; else g_pass++;
    printf("%s corpus-compile %s: %d agree, %d disagree, %d snippets skipped\n", disagree ? "FAIL" : "PASS", path, agree, disagree, skipped);
    /* adjacent VS -> FS pairs */
    for (int i = 0; i + 1 < n; i++) {
        if (!standalone(sh[i].src) || !standalone(sh[i + 1].src) || sh[i].stage != 0 || sh[i + 1].stage != 1 || !sh[i].ok_a || !sh[i + 1].ok_a) continue;
        [EAGLContext setCurrentContext:ectx];
        int o1, o2;
        GLuint v = shader(&AP, GL_VERTEX_SHADER, sh[i].src, &o1, NULL, 0), fr = shader(&AP, GL_FRAGMENT_SHADER, sh[i + 1].src, &o2, NULL, 0);
        GLuint p = glCreateProgram(); glAttachShader(p, v); glAttachShader(p, fr); glLinkProgram(p);
        GLint linked = 0; glGetProgramiv(p, GL_LINK_STATUS, &linked);
        glDeleteProgram(p); glDeleteShader(v); glDeleteShader(fr);
        if (!linked) continue;
        g_pair_vs = sh[i].src; g_pair_fs = sh[i + 1].src;
        char name[96]; snprintf(name, sizeof name, "pair %s+%s", sh[i].tag, sh[i + 1].tag);
        run_scene(name, sc_pair, 3, 8, 0, ectx, nctx);
    }
}

static void log_line(const char *m) { puts(m); }
int main(int argc, char **argv) {
    @autoreleasepool {
        init_tables();
        g_outdir = getenv("NGL_DIFF_OUT");
        EAGLContext *ectx = [[EAGLContext alloc] initWithAPI:kEAGLRenderingAPIOpenGLES2];
        if (!ectx) { printf("FAIL no EAGL GLES2 context on this host\n"); return 2; }
        [EAGLContext setCurrentContext:ectx];
        printf("oracle: %s | %s | %s\n", glGetString(GL_VENDOR), glGetString(GL_RENDERER), glGetString(GL_VERSION));
        { GLint sb = 0; glGetIntegerv(GL_SUBPIXEL_BITS, &sb); printf("oracle SUBPIXEL_BITS=%d\n", sb); }
        ngl_ctx *nctx = ngl_create(NULL);
        { const char *e = getenv("NGL_BENCH"); g_bench = e ? atoi(e) : 0; }
        g_ngl_da = (void (*)(GLenum, GLint, GLsizei))NG.glDrawArrays; g_ngl_de = (void (*)(GLenum, GLsizei, GLenum, const void *))NG.glDrawElements;
        NG.glDrawArrays = (__typeof__(NG.glDrawArrays))timed_da; NG.glDrawElements = (__typeof__(NG.glDrawElements))timed_de;
        ngl_set_log(log_line);
        struct { const char *n; scene_fn f; int tol, maxbad, info; } sc[] = {
            { "clear+scissor+mask", sc_clear, 1, 0, 0 },
            { "fan+additive-edges", sc_tris, 2, 3, 0 },   /* <=3: pixel centres within float rounding of an edge (exact ties) */
            { "pixel-centre-edges", sc_quad_edges, 1, 0, 0 },
            { "tex-nearest-repeat", sc_tex_nearest, 1, 0, 0 },
            { "tex-linear-repeat", sc_tex_linear, 2, 0, 0 },
            { "tex-linear-mirror", sc_tex_mirror, 2, 0, 0 },
            { "tex-npot-clamp", sc_tex_npot_clamp, 2, 0, 0 },
            { "tex-npot-repeat-incomplete", sc_tex_npot_repeat, 1, 0, 0 },
            { "tex-mip-incomplete", sc_tex_incomplete_mip, 1, 0, 0 },
            { "tex-formats", sc_tex_formats, 2, 0, 0 },
            { "blend-modes", sc_blend, 2, 0, 0 },
            { "depth+stencil", sc_depth_stencil, 2, 3, 0 },   /* same exact-tie allowance */
            { "indexed+attrib-types", sc_indexed, 2, 0, 0 },
            { "cubemap", sc_cube, 1, 0, 0 },
            { "uniforms+loops+discard", sc_uniforms, 2, 0, 0 },
            { "cull+frontfacing", sc_cull, 2, 0, 0 },
            { "perspective+near-clip", sc_perspective_clip, 2, 8, 0 },
            { "render-to-texture", sc_rtt, 2, 0, 0 },
            { "queries+errors", sc_queries, 0, 0, 0 },
            { "mipmap-minify", sc_mipmap_minify, 2, 0, 1 },
        };
        for (size_t i = 0; i < sizeof sc / sizeof sc[0]; i++) run_scene(sc[i].n, sc[i].f, sc[i].tol, sc[i].maxbad, sc[i].info, ectx, nctx);
        for (int i = 1; i < argc; i++) run_corpus(argv[i], ectx, nctx);
        ngl_stats st = ngl_get_stats(nctx);
        printf("ngl stats: draws=%u tris=%u frags=%u discarded=%u compiles=%u compile_fail=%u links=%u link_fail=%u\n",
               st.draws, st.triangles, st.fragments, st.discarded, st.compiles, st.compile_fail, st.links, st.link_fail);
        if (g_bench) printf("ngl-bench K=%d draw_ms=%.1f frags=%u\n", g_bench, g_draw_ns / 1e6, st.fragments);
        printf("RESULT %s: %d pass, %d fail, %d informational\n", g_fail ? "FAIL" : "PASS", g_pass, g_fail, g_info);
        ngl_destroy(nctx);
        return g_fail ? 1 : 0;
    }
}
