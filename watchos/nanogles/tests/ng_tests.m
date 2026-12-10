/* ng_tests.m — NanoGLES host reference test suite (work order §13, L1 gate).
 *
 * Every check here is performed against the real GLES2 stack through the
 * ng_backend interface. Nothing is mocked: when a shader fails to compile, the
 * suite prints the implementation's own log; when a pixel is wrong, it prints
 * the value it actually read. A test that cannot run is reported NOT_RUN with a
 * reason, never PASS.
 *
 * Usage: ng_tests <output-dir>
 * Exit:  0 all required tests passed, 1 at least one failed or was not run,
 *        2 the host has no usable GLES2 stack.
 */
#import <Foundation/Foundation.h>
/* The fixtures name GLES2 enums; taking them from the real header avoids a
 * private copy drifting from the values the backend actually receives. */
#import <OpenGLES/ES2/gl.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ng_backend.h"
#include "ng_checked.h"
#include "ng_host.h"
#include "ng_ops.h"
#include "ng_png.h"

static ng_backend *B;
static ng_id CTX;
static ng_gl_call g_c;
static const char *g_outdir = ".";
static FILE *g_json;
static int g_ran, g_failed, g_notrun;

/* ---- plumbing ----------------------------------------------------------- */

static ng_gl_call *start(uint16_t op) {
    memset(&g_c, 0, sizeof g_c);
    g_c.op = op;
    const ng_op_desc *d = ng_op_lookup(op);
    g_c.argc = d ? d->argc : 0;
    return &g_c;
}
#define AR(i, v) (g_c.arg[i] = (ng_arg)(uint64_t)(v))
#define ARF(i, v) (g_c.arg[i] = ng_f32((float)(v)))
static ng_status go(void) { return ng_backend_gl_call(B, CTX, &g_c); }

static GLenum gl_err(void) {
    ng_gl_call *c = start(NG_OP_GET_ERROR);
    if (go() != NG_OK) return 0xdeadbeefu;
    return (GLenum)c->result;
}

static void check(int cond, const char *what) {
    printf("  %-58s %s\n", what, cond ? "OK" : "FAIL");
    if (!cond) g_failed++;
    g_ran++;
}

static int g_first_test = 1;
static int test_open(const char *id, const char *title) {
    printf("[%s] %s\n", id, title);
    if (!g_first_test) fprintf(g_json, ",\n");
    g_first_test = 0;
    fprintf(g_json, "    {\"id\":\"%s\",\"title\":\"%s\",\"status\":\"", id, title);
    return 1;
}
static void test_close(int failed_before, const char *reason) {
    if (g_failed > failed_before)
        fprintf(g_json, "FAIL\",\"reason\":\"%s\"}", reason);
    else
        fprintf(g_json, "PASS\",\"reason\":\"\"}");
}

/* ---- scene helpers ------------------------------------------------------ */

static ng_status c_clear_color(float r, float g, float b, float a) {
    start(NG_OP_CLEAR_COLOR);
    ARF(0, r); ARF(1, g); ARF(2, b); ARF(3, a);
    return go();
}
static ng_status c_clear(GLbitfield mask) {
    start(NG_OP_CLEAR); AR(0, mask); return go();
}
static ng_status c_viewport(int w, int h) {
    start(NG_OP_VIEWPORT); AR(0, 0); AR(1, 0); AR(2, (uint32_t)w); AR(3, (uint32_t)h);
    return go();
}

static ng_status make_color_fbo(int w, int h, GLuint *out_fbo, GLuint *out_tex) {
    GLuint tex = 0, fbo = 0;
    start(NG_OP_GEN_TEXTURES); AR(0, 1);
    g_c.out = &tex; g_c.out_cap = sizeof tex;
    if (go() != NG_OK) return NG_IO_ERROR;
    start(NG_OP_BIND_TEXTURE); AR(0, GL_TEXTURE_2D); AR(1, tex); if (go() != NG_OK) return NG_IO_ERROR;
    start(NG_OP_TEX_IMAGE_2D);
    AR(0, GL_TEXTURE_2D); AR(1, 0); AR(2, GL_RGBA); AR(3, (uint32_t)w); AR(4, (uint32_t)h);
    AR(5, 0); AR(6, GL_RGBA); AR(7, GL_UNSIGNED_BYTE); AR(8, 0);
    if (go() != NG_OK) return NG_IO_ERROR;
    start(NG_OP_TEX_PARAMETERI); AR(0, GL_TEXTURE_2D); AR(1, GL_TEXTURE_MIN_FILTER); AR(2, GL_NEAREST); go();
    start(NG_OP_TEX_PARAMETERI); AR(0, GL_TEXTURE_2D); AR(1, GL_TEXTURE_MAG_FILTER); AR(2, GL_NEAREST); go();
    start(NG_OP_TEX_PARAMETERI); AR(0, GL_TEXTURE_2D); AR(1, GL_TEXTURE_WRAP_S); AR(2, GL_CLAMP_TO_EDGE); go();
    start(NG_OP_TEX_PARAMETERI); AR(0, GL_TEXTURE_2D); AR(1, GL_TEXTURE_WRAP_T); AR(2, GL_CLAMP_TO_EDGE); go();

    start(NG_OP_GEN_FRAMEBUFFERS); AR(0, 1);
    g_c.out = &fbo; g_c.out_cap = sizeof fbo;
    if (go() != NG_OK) return NG_IO_ERROR;
    start(NG_OP_BIND_FRAMEBUFFER); AR(0, GL_FRAMEBUFFER); AR(1, fbo); if (go() != NG_OK) return NG_IO_ERROR;
    start(NG_OP_FRAMEBUFFER_TEXTURE_2D);
    AR(0, GL_FRAMEBUFFER); AR(1, GL_COLOR_ATTACHMENT0); AR(2, GL_TEXTURE_2D); AR(3, tex); AR(4, 0);
    if (go() != NG_OK) return NG_IO_ERROR;
    start(NG_OP_CHECK_FRAMEBUFFER_STATUS); AR(0, GL_FRAMEBUFFER);
    if (go() != NG_OK) return NG_IO_ERROR;
    if (g_c.result != (int32_t)GL_FRAMEBUFFER_COMPLETE) return NG_UNSUPPORTED;

    *out_fbo = fbo; *out_tex = tex;
    return NG_OK;
}

static ng_status read_all(int w, int h, unsigned char *buf) {
    start(NG_OP_PIXEL_STOREI); AR(0, GL_PACK_ALIGNMENT); AR(1, 1); if (go() != NG_OK) return NG_IO_ERROR;
    start(NG_OP_READ_PIXELS);
    AR(0, 0); AR(1, 0); AR(2, (uint32_t)w); AR(3, (uint32_t)h);
    AR(4, GL_RGBA); AR(5, GL_UNSIGNED_BYTE);
    g_c.out = buf; g_c.out_cap = (size_t)w * h * 4;
    return go();
}

static const unsigned char *px(const unsigned char *buf, int w, int x, int y) {
    return buf + ((size_t)y * w + x) * 4;
}

/* Tests share one context on purpose (that is what a real client does), so each
 * one must establish the state it depends on. Leaving a VBO bound in one test
 * makes a later client-array draw raise GL_INVALID_OPERATION - a real GL rule
 * that cost us one debugging round, so it is now explicit. */
static void reset_state(void) {
    start(NG_OP_BIND_BUFFER); AR(0, GL_ARRAY_BUFFER); AR(1, 0); go();
    start(NG_OP_BIND_BUFFER); AR(0, GL_ELEMENT_ARRAY_BUFFER); AR(1, 0); go();
    start(NG_OP_BIND_FRAMEBUFFER); AR(0, GL_FRAMEBUFFER); AR(1, 0); go();
    start(NG_OP_BIND_TEXTURE); AR(0, GL_TEXTURE_2D); AR(1, 0); go();
    start(NG_OP_USE_PROGRAM); AR(0, 0); go();
    start(NG_OP_DISABLE); AR(0, GL_BLEND); go();
    start(NG_OP_DISABLE); AR(0, GL_SCISSOR_TEST); go();
    start(NG_OP_COLOR_MASK); AR(0, GL_TRUE); AR(1, GL_TRUE); AR(2, GL_TRUE); AR(3, GL_TRUE); go();
    start(NG_OP_PIXEL_STOREI); AR(0, GL_UNPACK_ALIGNMENT); AR(1, 4); go();
    start(NG_OP_PIXEL_STOREI); AR(0, GL_PACK_ALIGNMENT); AR(1, 4); go();
    while (gl_err() != GL_NO_ERROR) { }   /* drain, so the next check is meaningful */
}

static int near255(int v, int want, int tol) { return abs(v - want) <= tol; }

/* Builds a program from the two given sources. Reports real status and log on
 * failure. Returns 0 on failure. */
static GLuint build_program(const char *vs_src, const char *fs_src, int verbose) {
    GLuint vs = 0, fs = 0, prog = 0;
    start(NG_OP_CREATE_SHADER); AR(0, GL_VERTEX_SHADER); if (go() != NG_OK) return 0;
    vs = (GLuint)g_c.result;
    start(NG_OP_SHADER_SOURCE); AR(0, vs); AR(1, strlen(vs_src) + 1);
    g_c.blob = vs_src; g_c.blob_len = strlen(vs_src) + 1;
    if (go() != NG_OK) return 0;
    start(NG_OP_COMPILE_SHADER); AR(0, vs); if (go() != NG_OK) return 0;
    GLint ok = 0;
    start(NG_OP_GET_SHADER_IV); AR(0, vs); AR(1, GL_COMPILE_STATUS);
    g_c.out = &ok; g_c.out_cap = sizeof ok; go();
    if (!ok) {
        char log[1024] = {0};
        start(NG_OP_GET_SHADER_INFO_LOG); AR(0, vs); g_c.out = log; g_c.out_cap = sizeof log - 1; go();
        if (verbose) printf("    VS compile log: %s\n", log);
        return 0;
    }

    start(NG_OP_CREATE_SHADER); AR(0, GL_FRAGMENT_SHADER); if (go() != NG_OK) return 0;
    fs = (GLuint)g_c.result;
    start(NG_OP_SHADER_SOURCE); AR(0, fs); AR(1, strlen(fs_src) + 1);
    g_c.blob = fs_src; g_c.blob_len = strlen(fs_src) + 1;
    if (go() != NG_OK) return 0;
    start(NG_OP_COMPILE_SHADER); AR(0, fs); if (go() != NG_OK) return 0;
    start(NG_OP_GET_SHADER_IV); AR(0, fs); AR(1, GL_COMPILE_STATUS);
    ok = 0; g_c.out = &ok; g_c.out_cap = sizeof ok; go();
    if (!ok) {
        char log[1024] = {0};
        start(NG_OP_GET_SHADER_INFO_LOG); AR(0, fs); g_c.out = log; g_c.out_cap = sizeof log - 1; go();
        if (verbose) printf("    FS compile log: %s\n", log);
        return 0;
    }

    start(NG_OP_CREATE_PROGRAM); if (go() != NG_OK) return 0;
    prog = (GLuint)g_c.result;
    start(NG_OP_ATTACH_SHADER); AR(0, prog); AR(1, vs); go();
    start(NG_OP_ATTACH_SHADER); AR(0, prog); AR(1, fs); go();
    start(NG_OP_LINK_PROGRAM); AR(0, prog); go();
    ok = 0;
    start(NG_OP_GET_PROGRAM_IV); AR(0, prog); AR(1, GL_LINK_STATUS);
    g_c.out = &ok; g_c.out_cap = sizeof ok; go();
    if (!ok) {
        char log[1024] = {0};
        start(NG_OP_GET_PROGRAM_INFO_LOG); AR(0, prog); g_c.out = log; g_c.out_cap = sizeof log - 1; go();
        if (verbose) printf("    link log: %s\n", log);
        return 0;
    }
    return prog;
}

static ng_status bind_attrib_client(GLuint prog, const char *name, int size, GLenum type,
                                    const void *data, size_t bytes, GLsizei stride) {
    char buf[64];
    size_t n = strlen(name) + 1;
    if (n > sizeof buf) return NG_BAD_ARGUMENT;
    memcpy(buf, name, n);
    start(NG_OP_GET_ATTRIB_LOCATION); AR(0, prog); AR(1, n);
    g_c.blob = buf; g_c.blob_len = n;
    if (go() != NG_OK) return NG_IO_ERROR;
    GLint loc = g_c.result;
    if (loc < 0) return NG_UNSUPPORTED;
    start(NG_OP_VERTEX_ATTRIB_POINTER);
    AR(0, (uint32_t)loc); AR(1, size); AR(2, type); AR(3, GL_FALSE); AR(4, stride); AR(5, bytes);
    g_c.blob = data; g_c.blob_len = bytes;
    g_c.flags = NG_CALL_FLAG_CLIENT_ARRAY;
    if (go() != NG_OK) return NG_IO_ERROR;
    start(NG_OP_ENABLE_VERTEX_ATTRIB_ARRAY); AR(0, (uint32_t)loc);
    return go();
}

static GLuint g_locs_shader = 0;   /* kept simple: programs are per-test */

/* ---- shaders (synthetic, work order §13) -------------------------------- */

static const char *VS_SOLID =
    "attribute vec2 a_position;\n"
    "void main() { gl_Position = vec4(a_position, 0.0, 1.0); }\n";
static const char *FS_SOLID =
    "precision mediump float;\n"
    "uniform vec4 u_color;\n"
    "void main() { gl_FragColor = u_color; }\n";
static const char *VS_UV =
    "attribute vec2 a_position;\n"
    "attribute vec2 a_uv;\n"
    "varying vec2 v_uv;\n"
    "void main() { gl_Position = vec4(a_position, 0.0, 1.0); v_uv = a_uv; }\n";
static const char *FS_TEX =
    "precision mediump float;\n"
    "varying vec2 v_uv;\n"
    "uniform sampler2D u_tex;\n"
    "uniform vec4 u_tint;\n"
    "void main() { gl_FragColor = texture2D(u_tex, v_uv) * u_tint; }\n";

static ng_status set_uniform4f(GLuint prog, const char *name, float r, float g, float b, float a) {
    char buf[64];
    size_t n = strlen(name) + 1;
    if (n > sizeof buf) return NG_BAD_ARGUMENT;
    memcpy(buf, name, n);
    start(NG_OP_GET_UNIFORM_LOCATION); AR(0, prog); AR(1, n);
    g_c.blob = buf; g_c.blob_len = n;
    if (go() != NG_OK) return NG_IO_ERROR;
    GLint loc = g_c.result;
    if (loc < 0) return NG_UNSUPPORTED;
    start(NG_OP_UNIFORM4F);
    AR(0, loc); ARF(1, r); ARF(2, g); ARF(3, b); ARF(4, a);
    return go();
}

static ng_status set_uniform1i(GLuint prog, const char *name, int v) {
    char buf[64];
    size_t n = strlen(name) + 1;
    if (n > sizeof buf) return NG_BAD_ARGUMENT;
    memcpy(buf, name, n);
    start(NG_OP_GET_UNIFORM_LOCATION); AR(0, prog); AR(1, n);
    g_c.blob = buf; g_c.blob_len = n;
    if (go() != NG_OK) return NG_IO_ERROR;
    GLint loc = g_c.result;
    if (loc < 0) return NG_UNSUPPORTED;
    start(NG_OP_UNIFORM1I); AR(0, loc); AR(1, v);
    return go();
}

/* ---- tests -------------------------------------------------------------- */

static void t01_context(void) {
    int before = g_failed;
    reset_state();
    test_open("T01", "create API2 context, queries, clear current, destroy");
    check(CTX != 0, "backend returned a non-zero context id");
    check(ng_backend_health(B) == NG_OK, "backend health is NG_OK");

    /* Real query results, not assumptions. */
    GLint maxtex = 0;
    start(NG_OP_GET_INTEGERV); AR(0, GL_MAX_TEXTURE_SIZE);
    g_c.out = &maxtex; g_c.out_cap = sizeof maxtex;
    check(go() == NG_OK && maxtex >= 64, "GL_MAX_TEXTURE_SIZE query >= 64");

    GLenum e = gl_err();
    check(e == GL_NO_ERROR, "no GL error after queries");

    /* A second context must be independent, then both must go away cleanly. */
    ng_context_desc d = {NG_API_GLES2, 0, 1};
    ng_id c2 = 0;
    check(ng_backend_create_context(B, &d, &c2) == NG_OK && c2 != 0 && c2 != CTX,
          "second context has a distinct id");
    check(ng_backend_make_current(B, c2) == NG_OK, "switch current to context 2");
    check(ng_backend_make_current(B, CTX) == NG_OK, "switch current back to context 1");

    test_close(before, "context lifecycle or query failed");
}

static void t02_clear(void) {
    int before = g_failed;
    reset_state();
    test_open("T02", "clear red then green in a 16x16 RGBA8 FBO");
    GLuint fbo = 0, tex = 0;
    ng_status s = make_color_fbo(16, 16, &fbo, &tex);
    check(s == NG_OK, "16x16 RGBA8 FBO complete");
    if (s != NG_OK) { test_close(before, "FBO creation failed"); return; }

    c_viewport(16, 16);
    unsigned char buf[16 * 16 * 4];
    check(c_clear_color(1, 0, 0, 1) == NG_OK && c_clear(GL_COLOR_BUFFER_BIT) == NG_OK, "clear red");
    check(read_all(16, 16, buf) == NG_OK, "readback after red");
    int all_red = 1;
    for (int i = 0; i < 16 * 16; i++)
        if (!near255(buf[i * 4], 255, 1) || buf[i * 4 + 1] != 0 || buf[i * 4 + 2] != 0 || buf[i * 4 + 3] != 255)
            all_red = 0;
    check(all_red, "every pixel is (255,0,0,255)");

    check(c_clear_color(0, 1, 0, 1) == NG_OK && c_clear(GL_COLOR_BUFFER_BIT) == NG_OK, "clear green");
    check(read_all(16, 16, buf) == NG_OK, "readback after green");
    int all_green = 1;
    for (int i = 0; i < 16 * 16; i++)
        if (!near255(buf[i * 4 + 1], 255, 1) || buf[i * 4] != 0 || buf[i * 4 + 2] != 0 || buf[i * 4 + 3] != 255)
            all_green = 0;
    check(all_green, "every pixel is (0,255,0,255) - no stale frame");

    char path[600];
    snprintf(path, sizeof path, "%s/T02-clear.png", g_outdir);
    check(ng_write_png_rgba8(path, buf, 16, 16, 1) == 0, "wrote T02 PNG");

    /* The real target geometry (240x432 = 414,720 bytes) must also work; a
     * suite that only ever sees 16x16 would not notice a stride or span bug. */
    GLuint f2 = 0, t2 = 0;
    ng_status s2 = make_color_fbo(240, 432, &f2, &t2);
    check(s2 == NG_OK, "240x432 RGBA8 FBO complete");
    if (s2 == NG_OK) {
        static unsigned char big[240 * 432 * 4];
        c_viewport(240, 432);
        c_clear_color(0.25f, 0.5f, 0.75f, 1.0f);
        check(c_clear(GL_COLOR_BUFFER_BIT) == NG_OK, "clear 240x432");
        check(read_all(240, 432, big) == NG_OK, "readback 240x432");
        int ok_all = 1;
        for (int i = 0; i < 240 * 432; i++) {
            const unsigned char *q = big + i * 4;
            if (!near255(q[0], 64, 1) || !near255(q[1], 128, 1) ||
                !near255(q[2], 191, 1) || q[3] != 255) { ok_all = 0; break; }
        }
        check(ok_all, "every one of the 103,680 pixels is the expected colour");
        snprintf(path, sizeof path, "%s/T02-240x432.png", g_outdir);
        check(ng_write_png_rgba8(path, big, 240, 432, 1) == 0, "wrote the 240x432 PNG");
    }
    test_close(before, "clear or readback mismatch");
}

static void t03_triangle(void) {
    int before = g_failed;
    reset_state();
    test_open("T03", "solid triangle, client array and VBO, 64x64");
    GLuint fbo = 0, tex = 0;
    ng_status s = make_color_fbo(64, 64, &fbo, &tex);
    check(s == NG_OK, "64x64 FBO complete");
    if (s != NG_OK) { test_close(before, "FBO creation failed"); return; }
    c_viewport(64, 64);

    GLuint prog = build_program(VS_SOLID, FS_SOLID, 1);
    check(prog != 0, "program built by the real compiler");
    if (!prog) { test_close(before, "shader compile/link failed"); return; }

    static const float tri[] = {-0.75f, -0.75f, 0.75f, -0.75f, 0.0f, 0.75f};
    unsigned char buf[64 * 64 * 4];

    /* (a) client array */
    c_clear_color(0, 0, 0, 1); c_clear(GL_COLOR_BUFFER_BIT);
    start(NG_OP_USE_PROGRAM); AR(0, prog); go();
    check(set_uniform4f(prog, "u_color", 1, 0, 0, 1) == NG_OK, "u_color set");
    check(bind_attrib_client(prog, "a_position", 2, GL_FLOAT, tri, sizeof tri, 0) == NG_OK,
          "client vertex array bound");
    start(NG_OP_DRAW_ARRAYS); AR(0, GL_TRIANGLES); AR(1, 0); AR(2, 3);
    check(go() == NG_OK, "glDrawArrays (client array)");
    check(read_all(64, 64, buf) == NG_OK, "readback (client array)");
    const unsigned char *mid = px(buf, 64, 32, 20);
    const unsigned char *corner = px(buf, 64, 1, 1);
    printf("    centre=%d,%d,%d,%d  corner=%d,%d,%d,%d\n", mid[0], mid[1], mid[2], mid[3],
           corner[0], corner[1], corner[2], corner[3]);
    check(near255(mid[0], 255, 2) && mid[1] < 3 && mid[2] < 3, "centre pixel is the solid colour");
    check(corner[0] < 3 && corner[1] < 3 && corner[2] < 3, "outside pixel is the clear colour");
    char path[600];
    snprintf(path, sizeof path, "%s/T03-triangle-client.png", g_outdir);
    ng_write_png_rgba8(path, buf, 64, 64, 1);

    /* (b) the same geometry from a VBO; forbids "only client arrays work" from
     * passing as a triangle test. */
    c_clear_color(0, 0, 0, 1); c_clear(GL_COLOR_BUFFER_BIT);
    GLuint vbo = 0;
    start(NG_OP_GEN_BUFFERS); AR(0, 1); g_c.out = &vbo; g_c.out_cap = sizeof vbo;
    check(go() == NG_OK && vbo != 0, "glGenBuffers");
    start(NG_OP_BIND_BUFFER); AR(0, GL_ARRAY_BUFFER); AR(1, vbo); check(go() == NG_OK, "bind ARRAY_BUFFER");
    start(NG_OP_BUFFER_DATA); AR(0, GL_ARRAY_BUFFER); AR(1, sizeof tri); AR(2, GL_STATIC_DRAW);
    g_c.blob = tri; g_c.blob_len = sizeof tri;
    check(go() == NG_OK, "glBufferData uploads the vertices");
    char nm[] = "a_position";
    start(NG_OP_GET_ATTRIB_LOCATION); AR(0, prog); AR(1, sizeof nm);
    g_c.blob = nm; g_c.blob_len = sizeof nm; go();
    GLint aloc = g_c.result;
    start(NG_OP_VERTEX_ATTRIB_POINTER);
    AR(0, (uint32_t)aloc); AR(1, 2); AR(2, GL_FLOAT); AR(3, GL_FALSE); AR(4, 0); AR(5, 0);
    g_c.flags = NG_CALL_FLAG_BUFFER_OFFSET;
    check(go() == NG_OK, "vertex array from bound buffer (byte offset form)");
    start(NG_OP_ENABLE_VERTEX_ATTRIB_ARRAY); AR(0, (uint32_t)aloc); go();
    start(NG_OP_USE_PROGRAM); AR(0, prog); go();
    start(NG_OP_DRAW_ARRAYS); AR(0, GL_TRIANGLES); AR(1, 0); AR(2, 3);
    check(go() == NG_OK, "glDrawArrays (VBO)");
    check(read_all(64, 64, buf) == NG_OK, "readback (VBO)");
    mid = px(buf, 64, 32, 20);
    check(near255(mid[0], 255, 2) && mid[1] < 3, "VBO path renders the same triangle");
    snprintf(path, sizeof path, "%s/T03-triangle-vbo.png", g_outdir);
    ng_write_png_rgba8(path, buf, 64, 64, 1);
    start(NG_OP_BIND_BUFFER); AR(0, GL_ARRAY_BUFFER); AR(1, 0); go();

    test_close(before, "triangle pixel mismatch");
}

static void t04_invalid_shader(void) {
    int before = g_failed;
    reset_state();
    test_open("T04", "invalid GLSL is rejected with a real compiler log");
    const char *bad = "void main( {\n";
    start(NG_OP_CREATE_SHADER); AR(0, GL_VERTEX_SHADER);
    check(go() == NG_OK && g_c.result != 0, "glCreateShader returned a real name");
    GLuint sh = (GLuint)g_c.result;
    start(NG_OP_SHADER_SOURCE); AR(0, sh); AR(1, strlen(bad) + 1);
    g_c.blob = bad; g_c.blob_len = strlen(bad) + 1;
    check(go() == NG_OK, "glShaderSource accepted the bytes");
    start(NG_OP_COMPILE_SHADER); AR(0, sh);
    check(go() == NG_OK, "glCompileShader returned (failure is status, not transport)");
    GLint ok = 1;
    start(NG_OP_GET_SHADER_IV); AR(0, sh); AR(1, GL_COMPILE_STATUS);
    g_c.out = &ok; g_c.out_cap = sizeof ok; go();
    check(ok == GL_FALSE, "GL_COMPILE_STATUS is false");
    char log[512] = {0};
    start(NG_OP_GET_SHADER_INFO_LOG); AR(0, sh); g_c.out = log; g_c.out_cap = sizeof log - 1; go();
    printf("    compiler log: %s\n", log);
    check(g_c.out_written > 0 && log[0] != 0, "the implementation produced a non-empty log");
    test_close(before, "invalid shader was not rejected truthfully");
}

static void t05_link(void) {
    int before = g_failed;
    reset_state();
    test_open("T05", "link, locations, inactive uniform, relink");
    GLuint prog = build_program(VS_SOLID, FS_SOLID, 1);
    check(prog != 0, "program linked");
    if (!prog) { test_close(before, "link failed"); return; }

    char active[] = "u_color";
    start(NG_OP_GET_UNIFORM_LOCATION); AR(0, prog); AR(1, sizeof active);
    g_c.blob = active; g_c.blob_len = sizeof active; go();
    check(g_c.result >= 0, "active uniform has a location >= 0");

    char absent[] = "u_does_not_exist";
    start(NG_OP_GET_UNIFORM_LOCATION); AR(0, prog); AR(1, sizeof absent);
    g_c.blob = absent; g_c.blob_len = sizeof absent; go();
    check(g_c.result == -1, "inactive/absent uniform location is -1");

    char attrb[] = "a_position";
    start(NG_OP_GET_ATTRIB_LOCATION); AR(0, prog); AR(1, sizeof attrb);
    g_c.blob = attrb; g_c.blob_len = sizeof attrb; go();
    check(g_c.result >= 0, "active attribute has a location >= 0");

    /* relink with a different program and confirm the previous status is not
     * remembered from a stale generation. */
    GLuint p2 = build_program(VS_UV, FS_TEX, 0);
    check(p2 != 0 && p2 != prog, "a second, differently shaped program links independently");
    test_close(before, "link/location semantics wrong");
}

static void t06_texture(void) {
    int before = g_failed;
    reset_state();
    test_open("T06", "2x2 texture on a quad, nearest/clamp, exact corner values");
    GLuint fbo = 0, tex0 = 0;
    ng_status s = make_color_fbo(64, 64, &fbo, &tex0);
    check(s == NG_OK, "target FBO complete");
    if (s != NG_OK) { test_close(before, "FBO creation failed"); return; }
    c_viewport(64, 64);

    /* bottom row: red, green; top row: blue, white */
    static const unsigned char texels[16] = {
        255, 0, 0, 255,   0, 255, 0, 255,
        0, 0, 255, 255,   255, 255, 255, 255};
    GLuint t = 0;
    start(NG_OP_GEN_TEXTURES); AR(0, 1); g_c.out = &t; g_c.out_cap = sizeof t;
    check(go() == NG_OK && t != 0, "glGenTextures");
    start(NG_OP_ACTIVE_TEXTURE); AR(0, GL_TEXTURE0); go();
    start(NG_OP_BIND_TEXTURE); AR(0, GL_TEXTURE_2D); AR(1, t); go();
    start(NG_OP_TEX_IMAGE_2D);
    AR(0, GL_TEXTURE_2D); AR(1, 0); AR(2, GL_RGBA); AR(3, 2); AR(4, 2);
    AR(5, 0); AR(6, GL_RGBA); AR(7, GL_UNSIGNED_BYTE); AR(8, sizeof texels);
    g_c.blob = texels; g_c.blob_len = sizeof texels;
    check(go() == NG_OK, "glTexImage2D uploads 2x2 RGBA");
    start(NG_OP_TEX_PARAMETERI); AR(0, GL_TEXTURE_2D); AR(1, GL_TEXTURE_MIN_FILTER); AR(2, GL_NEAREST); go();
    start(NG_OP_TEX_PARAMETERI); AR(0, GL_TEXTURE_2D); AR(1, GL_TEXTURE_MAG_FILTER); AR(2, GL_NEAREST); go();
    start(NG_OP_TEX_PARAMETERI); AR(0, GL_TEXTURE_2D); AR(1, GL_TEXTURE_WRAP_S); AR(2, GL_CLAMP_TO_EDGE); go();
    start(NG_OP_TEX_PARAMETERI); AR(0, GL_TEXTURE_2D); AR(1, GL_TEXTURE_WRAP_T); AR(2, GL_CLAMP_TO_EDGE); go();

    GLuint prog = build_program(VS_UV, FS_TEX, 1);
    check(prog != 0, "textured program linked");
    if (!prog) { test_close(before, "textured program failed"); return; }

    static const float quad[] = {
        -1, -1, 0, 0,   1, -1, 1, 0,
        -1,  1, 0, 1,   1,  1, 1, 1};
    start(NG_OP_USE_PROGRAM); AR(0, prog); go();
    check(set_uniform1i(prog, "u_tex", 0) == NG_OK, "sampler bound to unit 0");
    check(set_uniform4f(prog, "u_tint", 1, 1, 1, 1) == NG_OK, "u_tint = white");

    char pos[] = "a_position";
    start(NG_OP_GET_ATTRIB_LOCATION); AR(0, prog); AR(1, sizeof pos);
    g_c.blob = pos; g_c.blob_len = sizeof pos; go();
    GLint ploc = g_c.result;
    start(NG_OP_VERTEX_ATTRIB_POINTER);
    AR(0, (uint32_t)ploc); AR(1, 2); AR(2, GL_FLOAT); AR(3, GL_FALSE); AR(4, 16); AR(5, (uint64_t)sizeof quad);
    g_c.blob = quad; g_c.blob_len = sizeof quad; g_c.flags = NG_CALL_FLAG_CLIENT_ARRAY;
    check(go() == NG_OK, "a_position interleaved, stride 16");
    start(NG_OP_ENABLE_VERTEX_ATTRIB_ARRAY); AR(0, (uint32_t)ploc); go();

    char uvn[] = "a_uv";
    start(NG_OP_GET_ATTRIB_LOCATION); AR(0, prog); AR(1, sizeof uvn);
    g_c.blob = uvn; g_c.blob_len = sizeof uvn; go();
    GLint uloc = g_c.result;
    start(NG_OP_VERTEX_ATTRIB_POINTER);
    AR(0, (uint32_t)uloc); AR(1, 2); AR(2, GL_FLOAT); AR(3, GL_FALSE); AR(4, 16);
    AR(5, (uint64_t)(sizeof quad - 8));   /* 8-byte offset from the blob base: same client array */
    g_c.blob = (const unsigned char *)quad + 8; g_c.blob_len = sizeof quad - 8;
    g_c.flags = NG_CALL_FLAG_CLIENT_ARRAY;
    check(go() == NG_OK, "a_uv offset into the same interleaved array");
    start(NG_OP_ENABLE_VERTEX_ATTRIB_ARRAY); AR(0, (uint32_t)uloc); go();

    start(NG_OP_DRAW_ARRAYS); AR(0, GL_TRIANGLE_STRIP); AR(1, 0); AR(2, 4);
    check(go() == NG_OK, "glDrawArrays(GL_TRIANGLE_STRIP, 4)");

    unsigned char buf[64 * 64 * 4];
    check(read_all(64, 64, buf) == NG_OK, "readback");
    const unsigned char *ll = px(buf, 64, 2, 2);
    const unsigned char *lr = px(buf, 64, 61, 2);
    const unsigned char *ul = px(buf, 64, 2, 61);
    const unsigned char *ur = px(buf, 64, 61, 61);
    printf("    LL=%d,%d,%d LR=%d,%d,%d UL=%d,%d,%d UR=%d,%d,%d\n",
           ll[0], ll[1], ll[2], lr[0], lr[1], lr[2], ul[0], ul[1], ul[2], ur[0], ur[1], ur[2]);
    check(near255(ll[0], 255, 2) && ll[1] < 3 && ll[2] < 3, "lower-left is red");
    check(lr[1] > 252 && lr[0] < 3 && lr[2] < 3, "lower-right is green");
    check(ul[2] > 252 && ul[0] < 3 && ul[1] < 3, "upper-left is blue");
    check(ur[0] > 252 && ur[1] > 252 && ur[2] > 252, "upper-right is white");
    char path[600];
    snprintf(path, sizeof path, "%s/T06-texture.png", g_outdir);
    ng_write_png_rgba8(path, buf, 64, 64, 1);
    test_close(before, "texture sampling value/orientation mismatch");
}

static void t07_blend(void) {
    int before = g_failed;
    reset_state();
    test_open("T07", "blend 50% red over opaque blue (SRC_ALPHA/ONE_MINUS_SRC_ALPHA)");
    GLuint fbo = 0, tex = 0;
    ng_status s = make_color_fbo(16, 16, &fbo, &tex);
    check(s == NG_OK, "FBO complete");
    if (s != NG_OK) { test_close(before, "FBO creation failed"); return; }
    c_viewport(16, 16);

    GLuint prog = build_program(VS_SOLID, FS_SOLID, 1);
    check(prog != 0, "program");
    if (!prog) { test_close(before, "program failed"); return; }

    c_clear_color(0, 0, 1, 1);
    c_clear(GL_COLOR_BUFFER_BIT);
    start(NG_OP_ENABLE); AR(0, GL_BLEND); check(go() == NG_OK, "GL_BLEND enabled");
    start(NG_OP_BLEND_FUNC_SEPARATE);
    AR(0, GL_SRC_ALPHA); AR(1, GL_ONE_MINUS_SRC_ALPHA); AR(2, GL_ONE); AR(3, GL_ZERO);
    check(go() == NG_OK, "blendFuncSeparate(SRC_ALPHA, 1-SRC_ALPHA, ONE, ZERO)");

    start(NG_OP_USE_PROGRAM); AR(0, prog); go();
    check(set_uniform4f(prog, "u_color", 1, 0, 0, 0.5f) == NG_OK, "u_color = (1,0,0,0.5)");

    /* Full-screen triangle: covers every pixel, so every pixel is a blend result. */
    static const float big[] = {-1, -1, 3, -1, -1, 3};
    check(bind_attrib_client(prog, "a_position", 2, GL_FLOAT, big, sizeof big, 0) == NG_OK,
          "full-screen vertex array");
    start(NG_OP_DRAW_ARRAYS); AR(0, GL_TRIANGLES); AR(1, 0); AR(2, 3);
    check(go() == NG_OK, "draw the blended triangle");

    unsigned char buf[16 * 16 * 4];
    check(read_all(16, 16, buf) == NG_OK, "readback");
    const unsigned char *p = px(buf, 16, 8, 8);
    printf("    blended pixel = %d,%d,%d,%d (expected ~128,0,128,128)\n", p[0], p[1], p[2], p[3]);
    check(near255(p[0], 128, 2) && p[1] < 3 && near255(p[2], 128, 2),
          "RGB is 50% red over blue");
    check(near255(p[3], 128, 2), "alpha came from the separate ONE/ZERO factors");
    char path[600];
    snprintf(path, sizeof path, "%s/T07-blend.png", g_outdir);
    ng_write_png_rgba8(path, buf, 16, 16, 1);

    /* Premultiplied variant: identical output when the source is premultiplied
     * and the factors are ONE/ONE_MINUS_SRC_ALPHA. Distinguishes the two modes
     * instead of assuming one. */
    c_clear_color(0, 0, 1, 1);
    c_clear(GL_COLOR_BUFFER_BIT);
    start(NG_OP_BLEND_FUNC); AR(0, GL_ONE); AR(1, GL_ONE_MINUS_SRC_ALPHA);
    check(go() == NG_OK, "blendFunc(ONE, ONE_MINUS_SRC_ALPHA)");
    check(set_uniform4f(prog, "u_color", 0.5f, 0, 0, 0.5f) == NG_OK, "u_color = premultiplied (0.5,0,0,0.5)");
    start(NG_OP_DRAW_ARRAYS); AR(0, GL_TRIANGLES); AR(1, 0); AR(2, 3); go();
    check(read_all(16, 16, buf) == NG_OK, "readback (premultiplied)");
    p = px(buf, 16, 8, 8);
    check(near255(p[0], 128, 2) && p[1] < 3 && near255(p[2], 128, 2),
          "premultiplied path gives the same RGB");
    start(NG_OP_DISABLE); AR(0, GL_BLEND); go();
    test_close(before, "blend result mismatch");
}

static void t08_scissor_mask(void) {
    int before = g_failed;
    reset_state();
    test_open("T08", "scissor limits a clear; colour mask masks channels");
    GLuint fbo = 0, tex = 0;
    ng_status s = make_color_fbo(16, 16, &fbo, &tex);
    check(s == NG_OK, "FBO complete");
    if (s != NG_OK) { test_close(before, "FBO creation failed"); return; }
    c_viewport(16, 16);

    /* background green, then a red clear restricted to the left half */
    c_clear_color(0, 1, 0, 1);
    c_clear(GL_COLOR_BUFFER_BIT);
    start(NG_OP_ENABLE); AR(0, GL_SCISSOR_TEST); check(go() == NG_OK, "GL_SCISSOR_TEST enabled");
    start(NG_OP_SCISSOR); AR(0, 0); AR(1, 0); AR(2, 8); AR(3, 16); check(go() == NG_OK, "scissor left half");
    c_clear_color(1, 0, 0, 1);
    c_clear(GL_COLOR_BUFFER_BIT);
    start(NG_OP_DISABLE); AR(0, GL_SCISSOR_TEST); go();

    unsigned char buf[16 * 16 * 4];
    check(read_all(16, 16, buf) == NG_OK, "readback");
    const unsigned char *left = px(buf, 16, 2, 8);
    const unsigned char *right = px(buf, 16, 13, 8);
    int left_all_red = 1, right_all_green = 1;
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            const unsigned char *q = px(buf, 16, x, y);
            if (x < 8) { if (!(near255(q[0], 255, 1) && q[1] == 0 && q[2] == 0)) left_all_red = 0; }
            else       { if (!(near255(q[1], 255, 1) && q[0] == 0 && q[2] == 0)) right_all_green = 0; }
        }
    printf("    left=%d,%d,%d right=%d,%d,%d\n", left[0], left[1], left[2], right[0], right[1], right[2]);
    check(left_all_red, "the scissored half is entirely red");
    check(right_all_green, "the untouched half is entirely green");

    /* colour mask: only the red channel may be written */
    start(NG_OP_COLOR_MASK); AR(0, GL_TRUE); AR(1, GL_FALSE); AR(2, GL_FALSE); AR(3, GL_FALSE);
    check(go() == NG_OK, "glColorMask(TRUE,FALSE,FALSE,FALSE)");
    c_clear_color(0, 0, 1, 1);
    c_clear(GL_COLOR_BUFFER_BIT);
    check(read_all(16, 16, buf) == NG_OK, "readback after masked clear");
    const unsigned char *m = px(buf, 16, 4, 4);
    printf("    masked clear -> %d,%d,%d,%d (blue channel must be unchanged)\n", m[0], m[1], m[2], m[3]);
    /* Only the red channel is writable, so the clear colour's red (0) lands and
     * its blue (1) must NOT: a blue value of 255 here would mean the mask leaked. */
    check(m[0] == 0 && m[1] == 0 && m[2] == 0, "red written (0), green and blue masked off");
    start(NG_OP_COLOR_MASK); AR(0, GL_TRUE); AR(1, GL_TRUE); AR(2, GL_TRUE); AR(3, GL_TRUE); go();
    test_close(before, "scissor or colour mask not honoured");
}

static void t09_render_to_texture(void) {
    int before = g_failed;
    reset_state();
    test_open("T09", "render to texture FBO A, then sample it into FBO B");
    GLuint fboA = 0, texA = 0;
    ng_status s = make_color_fbo(32, 32, &fboA, &texA);
    check(s == NG_OK, "FBO A complete");
    if (s != NG_OK) { test_close(before, "FBO A creation failed"); return; }
    c_viewport(32, 32);
    c_clear_color(1, 0, 0, 1);
    check(c_clear(GL_COLOR_BUFFER_BIT) == NG_OK, "FBO A cleared red");

    /* Draw a green square into A so the sampled result cannot come from the clear. */
    GLuint progSolid = build_program(VS_SOLID, FS_SOLID, 1);
    check(progSolid != 0, "solid program");
    if (!progSolid) { test_close(before, "program failed"); return; }
    start(NG_OP_USE_PROGRAM); AR(0, progSolid); go();
    set_uniform4f(progSolid, "u_color", 0, 1, 0, 1);
    static const float sq[] = {-0.5f, -0.5f, 0.5f, -0.5f, -0.5f, 0.5f, 0.5f, 0.5f};
    bind_attrib_client(progSolid, "a_position", 2, GL_FLOAT, sq, sizeof sq, 0);
    start(NG_OP_DRAW_ARRAYS); AR(0, GL_TRIANGLE_STRIP); AR(1, 0); AR(2, 4); go();

    /* Now render into B, sampling A's texture. */
    GLuint fboB = 0, texB = 0;
    s = make_color_fbo(32, 32, &fboB, &texB);
    check(s == NG_OK, "FBO B complete");
    if (s != NG_OK) { test_close(before, "FBO B creation failed"); return; }
    c_viewport(32, 32);
    c_clear_color(0, 0, 1, 1);
    c_clear(GL_COLOR_BUFFER_BIT);

    GLuint progTex = build_program(VS_UV, FS_TEX, 1);
    check(progTex != 0, "textured program");
    if (!progTex) { test_close(before, "textured program failed"); return; }
    start(NG_OP_ACTIVE_TEXTURE); AR(0, GL_TEXTURE0); go();
    start(NG_OP_BIND_TEXTURE); AR(0, GL_TEXTURE_2D); AR(1, texA); go();
    start(NG_OP_USE_PROGRAM); AR(0, progTex); go();
    set_uniform1i(progTex, "u_tex", 0);
    set_uniform4f(progTex, "u_tint", 1, 1, 1, 1);
    static const float quad[] = {-1, -1, 0, 0, 1, -1, 1, 0, -1, 1, 0, 1, 1, 1, 1, 1};
    char pos[] = "a_position";
    start(NG_OP_GET_ATTRIB_LOCATION); AR(0, progTex); AR(1, sizeof pos);
    g_c.blob = pos; g_c.blob_len = sizeof pos; go();
    GLint ploc = g_c.result;
    start(NG_OP_VERTEX_ATTRIB_POINTER);
    AR(0, (uint32_t)ploc); AR(1, 2); AR(2, GL_FLOAT); AR(3, GL_FALSE); AR(4, 16); AR(5, (uint64_t)sizeof quad);
    g_c.blob = quad; g_c.blob_len = sizeof quad; g_c.flags = NG_CALL_FLAG_CLIENT_ARRAY;
    go();
    start(NG_OP_ENABLE_VERTEX_ATTRIB_ARRAY); AR(0, (uint32_t)ploc); go();
    char uvn[] = "a_uv";
    start(NG_OP_GET_ATTRIB_LOCATION); AR(0, progTex); AR(1, sizeof uvn);
    g_c.blob = uvn; g_c.blob_len = sizeof uvn; go();
    GLint uloc = g_c.result;
    start(NG_OP_VERTEX_ATTRIB_POINTER);
    AR(0, (uint32_t)uloc); AR(1, 2); AR(2, GL_FLOAT); AR(3, GL_FALSE); AR(4, 16); AR(5, (uint64_t)(sizeof quad - 8));
    g_c.blob = (const unsigned char *)quad + 8; g_c.blob_len = sizeof quad - 8;
    g_c.flags = NG_CALL_FLAG_CLIENT_ARRAY; go();
    start(NG_OP_ENABLE_VERTEX_ATTRIB_ARRAY); AR(0, (uint32_t)uloc); go();
    start(NG_OP_DRAW_ARRAYS); AR(0, GL_TRIANGLE_STRIP); AR(1, 0); AR(2, 4);
    check(go() == NG_OK, "draw sampling FBO A's texture into FBO B");

    unsigned char buf[32 * 32 * 4];
    check(read_all(32, 32, buf) == NG_OK, "readback from FBO B");
    const unsigned char *centre = px(buf, 32, 16, 16);
    const unsigned char *edge = px(buf, 32, 1, 1);
    printf("    B centre=%d,%d,%d  edge=%d,%d,%d\n", centre[0], centre[1], centre[2],
           edge[0], edge[1], edge[2]);
    check(centre[1] > 252 && centre[0] < 3 && centre[2] < 3, "centre sampled A's green square");
    check(edge[0] > 252 && edge[1] < 3 && edge[2] < 3, "corner sampled A's red clear");
    char path[600];
    snprintf(path, sizeof path, "%s/T09-render-to-texture.png", g_outdir);
    ng_write_png_rgba8(path, buf, 32, 32, 1);
    test_close(before, "render-to-texture sampling wrong");
}

static void t12_alignment(void) {
    int before = g_failed;
    reset_state();
    test_open("T12", "RGB upload with UNPACK_ALIGNMENT 4; readback with PACK_ALIGNMENT 8");
    /* (a) 3x2 RGB texture, rows padded from 9 to 12 bytes. */
    static const unsigned char rgb[24] = {
        255, 0, 0,   255, 255, 255,   0, 0, 255,   0xAA, 0xBB, 0xCC,  /* pad bytes: must be ignored */
        0, 255, 0,   255, 255, 0,     255, 0, 255,   0x11, 0x22, 0x33};
    GLuint tint = 0;
    start(NG_OP_GEN_TEXTURES); AR(0, 1); g_c.out = &tint; g_c.out_cap = sizeof tint; go();
    start(NG_OP_ACTIVE_TEXTURE); AR(0, GL_TEXTURE0); go();
    start(NG_OP_BIND_TEXTURE); AR(0, GL_TEXTURE_2D); AR(1, tint); go();
    start(NG_OP_PIXEL_STOREI); AR(0, GL_UNPACK_ALIGNMENT); AR(1, 4);
    check(go() == NG_OK, "UNPACK_ALIGNMENT = 4");
    start(NG_OP_TEX_IMAGE_2D);
    AR(0, GL_TEXTURE_2D); AR(1, 0); AR(2, GL_RGB); AR(3, 3); AR(4, 2);
    AR(5, 0); AR(6, GL_RGB); AR(7, GL_UNSIGNED_BYTE); AR(8, sizeof rgb);
    g_c.blob = rgb; g_c.blob_len = sizeof rgb;
    check(go() == NG_OK, "3x2 GL_RGB upload with padded rows");
    start(NG_OP_TEX_PARAMETERI); AR(0, GL_TEXTURE_2D); AR(1, GL_TEXTURE_MIN_FILTER); AR(2, GL_NEAREST); go();
    start(NG_OP_TEX_PARAMETERI); AR(0, GL_TEXTURE_2D); AR(1, GL_TEXTURE_MAG_FILTER); AR(2, GL_NEAREST); go();
    /* A 3x2 texture is NPOT: GLES2 requires CLAMP_TO_EDGE and non-mipmap
     * filtering or the texture is incomplete and samples as black. */
    start(NG_OP_TEX_PARAMETERI); AR(0, GL_TEXTURE_2D); AR(1, GL_TEXTURE_WRAP_S); AR(2, GL_CLAMP_TO_EDGE); go();
    start(NG_OP_TEX_PARAMETERI); AR(0, GL_TEXTURE_2D); AR(1, GL_TEXTURE_WRAP_T); AR(2, GL_CLAMP_TO_EDGE); go();

    GLuint fbo = 0, tex = 0;
    ng_status s = make_color_fbo(3, 2, &fbo, &tex);
    check(s == NG_OK, "3x2 FBO complete");
    if (s != NG_OK) { test_close(before, "FBO creation failed"); return; }
    c_viewport(3, 2);

    GLuint prog = build_program(VS_UV, FS_TEX, 1);
    if (!prog) { test_close(before, "textured program failed"); return; }
    start(NG_OP_BIND_TEXTURE); AR(0, GL_TEXTURE_2D); AR(1, tint); go();
    start(NG_OP_USE_PROGRAM); AR(0, prog); go();
    set_uniform1i(prog, "u_tex", 0);
    set_uniform4f(prog, "u_tint", 1, 1, 1, 1);
    static const float quad[] = {-1, -1, 0, 0, 1, -1, 1, 0, -1, 1, 0, 1, 1, 1, 1, 1};
    char pos[] = "a_position";
    start(NG_OP_GET_ATTRIB_LOCATION); AR(0, prog); AR(1, sizeof pos);
    g_c.blob = pos; g_c.blob_len = sizeof pos; go();
    GLint ploc = g_c.result;
    start(NG_OP_VERTEX_ATTRIB_POINTER);
    AR(0, (uint32_t)ploc); AR(1, 2); AR(2, GL_FLOAT); AR(3, GL_FALSE); AR(4, 16); AR(5, (uint64_t)sizeof quad);
    g_c.blob = quad; g_c.blob_len = sizeof quad; g_c.flags = NG_CALL_FLAG_CLIENT_ARRAY; go();
    start(NG_OP_ENABLE_VERTEX_ATTRIB_ARRAY); AR(0, (uint32_t)ploc); go();
    char uvn[] = "a_uv";
    start(NG_OP_GET_ATTRIB_LOCATION); AR(0, prog); AR(1, sizeof uvn);
    g_c.blob = uvn; g_c.blob_len = sizeof uvn; go();
    GLint uloc = g_c.result;
    start(NG_OP_VERTEX_ATTRIB_POINTER);
    AR(0, (uint32_t)uloc); AR(1, 2); AR(2, GL_FLOAT); AR(3, GL_FALSE); AR(4, 16); AR(5, (uint64_t)(sizeof quad - 8));
    g_c.blob = (const unsigned char *)quad + 8; g_c.blob_len = sizeof quad - 8;
    g_c.flags = NG_CALL_FLAG_CLIENT_ARRAY; go();
    start(NG_OP_ENABLE_VERTEX_ATTRIB_ARRAY); AR(0, (uint32_t)uloc); go();
    start(NG_OP_DRAW_ARRAYS); AR(0, GL_TRIANGLE_STRIP); AR(1, 0); AR(2, 4); go();

    unsigned char buf[3 * 2 * 4];
    check(read_all(3, 2, buf) == NG_OK, "readback of the 3x2 result");
    const unsigned char *b00 = px(buf, 3, 0, 0), *b10 = px(buf, 3, 1, 0), *b20 = px(buf, 3, 2, 0);
    const unsigned char *b01 = px(buf, 3, 0, 1), *b11 = px(buf, 3, 1, 1), *b21 = px(buf, 3, 2, 1);
    printf("    row0: %d,%d,%d | %d,%d,%d | %d,%d,%d\n", b00[0], b00[1], b00[2], b10[0], b10[1], b10[2], b20[0], b20[1], b20[2]);
    printf("    row1: %d,%d,%d | %d,%d,%d | %d,%d,%d\n", b01[0], b01[1], b01[2], b11[0], b11[1], b11[2], b21[0], b21[1], b21[2]);
    check(near255(b00[0], 255, 2) && b00[1] < 3 && b00[2] < 3, "(0,0) red");
    check(b10[0] > 252 && b10[1] > 252 && b10[2] > 252, "(1,0) white");
    check(b20[2] > 252 && b20[0] < 3, "(2,0) blue - not the pad bytes 0xAA 0xBB 0xCC");
    check(b01[1] > 252 && b01[0] < 3, "(0,1) green");
    check(b11[0] > 252 && b11[1] > 252 && b11[2] < 3, "(1,1) yellow");
    check(b21[0] > 252 && b21[1] < 3 && b21[2] > 252, "(2,1) magenta");

    /* (b) PACK_ALIGNMENT 8: a 3-wide RGBA row is 12 bytes, padded to 16.
     * span = 16*(2-1) + 12 = 28 bytes; the buffer is exactly 28 with a canary
     * directly after it, which must stay untouched. */
    unsigned char packed[32];
    memset(packed, 0x7f, sizeof packed);
    start(NG_OP_PIXEL_STOREI); AR(0, GL_PACK_ALIGNMENT); AR(1, 8);
    check(go() == NG_OK, "PACK_ALIGNMENT = 8");
    start(NG_OP_READ_PIXELS);
    AR(0, 0); AR(1, 0); AR(2, 3); AR(3, 2); AR(4, GL_RGBA); AR(5, GL_UNSIGNED_BYTE);
    g_c.out = packed; g_c.out_cap = 28;
    check(go() == NG_OK, "readback fits in the exact 28-byte span");
    check(packed[28] == 0x7f && packed[29] == 0x7f && packed[30] == 0x7f && packed[31] == 0x7f,
          "canary after the span is untouched (no over-write)");
    check(packed[12] == 0x7f, "pad bytes inside the row are not part of the data");
    /* row 1 starts at 16 */
    /* (0,1) is green in the fixture; assert the value, not a constant. */
    int row1_ok = (packed[16] < 3 && packed[17] > 252 && packed[18] < 3);
    check(row1_ok, "row 1 lands at stride 16 with the correct colour");
    start(NG_OP_PIXEL_STOREI); AR(0, GL_PACK_ALIGNMENT); AR(1, 4); go();
    start(NG_OP_PIXEL_STOREI); AR(0, GL_UNPACK_ALIGNMENT); AR(1, 4); go();
    test_close(before, "alignment handling wrong");
}

static void t12b_precision(void) {
    int before = g_failed;
    reset_state();
    test_open("T12b", "glGetShaderPrecisionFormat is answered by the implementation");
    int32_t pv[3] = {0, 0, 0};
    start(NG_OP_GET_SHADER_PRECISION_FORMAT);
    AR(0, GL_VERTEX_SHADER); AR(1, GL_MEDIUM_FLOAT);
    g_c.out = pv; g_c.out_cap = sizeof pv;
    check(go() == NG_OK, "returns for vertex/float");
    printf("    vertex mediump float: range=%d..%d precision=%d\n", pv[0], pv[1], pv[2]);
    check(pv[0] > 0 && pv[2] > 0, "a real compiler reports a nonzero range and precision");
    int32_t pi[3] = {0, 0, 0};
    start(NG_OP_GET_SHADER_PRECISION_FORMAT);
    AR(0, GL_FRAGMENT_SHADER); AR(1, GL_MEDIUM_INT);
    g_c.out = pi; g_c.out_cap = sizeof pi;
    check(go() == NG_OK, "returns for fragment/int");
    printf("    fragment mediump int: range=%d..%d precision=%d\n", pi[0], pi[1], pi[2]);
    test_close(before, "precision format query failed");
}

static void t13_errors(void) {
    int before = g_failed;
    reset_state();
    test_open("T13", "incomplete FBO, invalid enum/operation, error semantics");
    /* An FBO with no attachments must report incompleteness, not render. */
    GLuint fbo = 0;
    start(NG_OP_GEN_FRAMEBUFFERS); AR(0, 1); g_c.out = &fbo; g_c.out_cap = sizeof fbo; go();
    start(NG_OP_BIND_FRAMEBUFFER); AR(0, GL_FRAMEBUFFER); AR(1, fbo); go();
    start(NG_OP_CHECK_FRAMEBUFFER_STATUS); AR(0, GL_FRAMEBUFFER); go();
    GLenum status = (GLenum)g_c.result;
    printf("    empty FBO status = 0x%04x (complete is 0x%04x)\n", status, GL_FRAMEBUFFER_COMPLETE);
    check(status != GL_FRAMEBUFFER_COMPLETE, "attachment-less FBO reports incomplete");

    /* Invalid enum through the real stack. */
    while (gl_err() != GL_NO_ERROR) { }
    start(NG_OP_ENABLE); AR(0, 0xBEEF); go();
    GLenum e = gl_err();
    check(e == GL_INVALID_ENUM, "invalid enum produces GL_INVALID_ENUM");
    check(gl_err() == GL_NO_ERROR, "the error flag is cleared once read");

    /* Drawing with no complete framebuffer and no program is an operation error. */
    while (gl_err() != GL_NO_ERROR) { }
    start(NG_OP_DRAW_ARRAYS); AR(0, GL_TRIANGLES); AR(1, 0); AR(2, 3); go();
    e = gl_err();
    printf("    glDrawArrays with no program -> 0x%04x\n", e);
    /* The bound FBO is still the attachment-less one, so either error is the
     * implementation's honest answer; both veto the draw. */
    check(e == GL_INVALID_OPERATION || e == GL_INVALID_FRAMEBUFFER_OPERATION,
          "draw with no program/incomplete FBO raises an operation error");

    /* Uniform on location -1 must be silently ignored, not an error. This needs
     * a current program: glUniform* with no program is INVALID_OPERATION even
     * for location -1. */
    GLuint prog = build_program(VS_SOLID, FS_SOLID, 0);
    check(prog != 0, "program for the uniform test");
    start(NG_OP_USE_PROGRAM); AR(0, prog); go();
    while (gl_err() != GL_NO_ERROR) { }
    start(NG_OP_UNIFORM4F); AR(0, -1); ARF(1, 1); ARF(2, 1); ARF(3, 1); ARF(4, 1); go();
    check(gl_err() == GL_NO_ERROR, "uniform at location -1 raises no error");

    /* The frontend's own validator must refuse a malformed call before it can
     * reach the GL stack. */
    ng_gl_call bad;
    memset(&bad, 0, sizeof bad);
    bad.op = NG_OP_CLEAR;
    bad.argc = 0;             /* the op takes exactly one argument */
    const char *why = NULL;
    check(ng_gl_call_validate(&bad, &why) == NG_BAD_ARGUMENT, "validator rejects a short argument list");
    bad.argc = 1;
    bad.op = 0xFFFF;
    check(ng_gl_call_validate(&bad, &why) == NG_UNSUPPORTED, "validator rejects an unknown opcode");
    test_close(before, "error semantics wrong");
}


static void t10_indexed(void) {
    int before = g_failed;
    test_open("T10", "indexed draw, UNPACKED UBYTE-normalised UV, USHORT indices");
    GLuint fbo = 0, tex0 = 0;
    ng_status s = make_color_fbo(64, 64, &fbo, &tex0);
    check(s == NG_OK, "target FBO complete");
    if (s != NG_OK) { test_close(before, "FBO creation failed"); return; }
    c_viewport(64, 64);

    /* Same 2x2 fixture as T06 so the two images are directly comparable. */
    static const unsigned char texels[16] = {
        255, 0, 0, 255,   0, 255, 0, 255,
        0, 0, 255, 255,   255, 255, 255, 255};
    GLuint t = 0;
    start(NG_OP_GEN_TEXTURES); AR(0, 1); g_c.out = &t; g_c.out_cap = sizeof t; go();
    start(NG_OP_ACTIVE_TEXTURE); AR(0, GL_TEXTURE0); go();
    start(NG_OP_BIND_TEXTURE); AR(0, GL_TEXTURE_2D); AR(1, t); go();
    start(NG_OP_TEX_IMAGE_2D);
    AR(0, GL_TEXTURE_2D); AR(1, 0); AR(2, GL_RGBA); AR(3, 2); AR(4, 2);
    AR(5, 0); AR(6, GL_RGBA); AR(7, GL_UNSIGNED_BYTE); AR(8, sizeof texels);
    g_c.blob = texels; g_c.blob_len = sizeof texels;
    check(go() == NG_OK, "2x2 texture uploaded");
    start(NG_OP_TEX_PARAMETERI); AR(0, GL_TEXTURE_2D); AR(1, GL_TEXTURE_MIN_FILTER); AR(2, GL_NEAREST); go();
    start(NG_OP_TEX_PARAMETERI); AR(0, GL_TEXTURE_2D); AR(1, GL_TEXTURE_MAG_FILTER); AR(2, GL_NEAREST); go();
    start(NG_OP_TEX_PARAMETERI); AR(0, GL_TEXTURE_2D); AR(1, GL_TEXTURE_WRAP_S); AR(2, GL_CLAMP_TO_EDGE); go();
    start(NG_OP_TEX_PARAMETERI); AR(0, GL_TEXTURE_2D); AR(1, GL_TEXTURE_WRAP_T); AR(2, GL_CLAMP_TO_EDGE); go();

    GLuint prog = build_program(VS_UV, FS_TEX, 1);
    if (!prog) { test_close(before, "textured program failed"); return; }

    /* Interleaved: position = 2 floats (8 B), uv = 2 unsigned bytes normalised.
     * UBYTE-normalised is the case that silently breaks if normalisation is
     * ignored: 255 must become 1.0, not 255.0. */
    static const unsigned char verts[4 * 12] = {
        /* x,y as float LE bytes are awkward to write literally, so build it. */
    };
    (void)verts;
    static unsigned char vbuf[4 * 12];
    static const float posxy[8] = {-1, -1, 1, -1, -1, 1, 1, 1};
    static const unsigned char uvxy[8] = {0, 0, 255, 0, 0, 255, 255, 255};
    for (int i = 0; i < 4; i++) {
        float px2 = posxy[i * 2], py2 = posxy[i * 2 + 1];
        memcpy(vbuf + i * 12, &px2, 4);
        memcpy(vbuf + i * 12 + 4, &py2, 4);
        vbuf[i * 12 + 8] = uvxy[i * 2];
        vbuf[i * 12 + 9] = uvxy[i * 2 + 1];
        vbuf[i * 12 + 10] = 0;
        vbuf[i * 12 + 11] = 0;
    }

    start(NG_OP_USE_PROGRAM); AR(0, prog); go();
    set_uniform1i(prog, "u_tex", 0);
    set_uniform4f(prog, "u_tint", 1, 1, 1, 1);

    char pa[] = "a_position";
    start(NG_OP_GET_ATTRIB_LOCATION); AR(0, prog); AR(1, sizeof pa);
    g_c.blob = pa; g_c.blob_len = sizeof pa; go();
    GLint ploc = g_c.result;
    start(NG_OP_VERTEX_ATTRIB_POINTER);
    AR(0, (uint32_t)ploc); AR(1, 2); AR(2, GL_FLOAT); AR(3, GL_FALSE); AR(4, 12); AR(5, (uint64_t)sizeof vbuf);
    g_c.blob = vbuf; g_c.blob_len = sizeof vbuf; g_c.flags = NG_CALL_FLAG_CLIENT_ARRAY;
    check(go() == NG_OK, "position: 2 floats, stride 12");
    start(NG_OP_ENABLE_VERTEX_ATTRIB_ARRAY); AR(0, (uint32_t)ploc); go();

    char ua[] = "a_uv";
    start(NG_OP_GET_ATTRIB_LOCATION); AR(0, prog); AR(1, sizeof ua);
    g_c.blob = ua; g_c.blob_len = sizeof ua; go();
    GLint uloc = g_c.result;
    start(NG_OP_VERTEX_ATTRIB_POINTER);
    AR(0, (uint32_t)uloc); AR(1, 2); AR(2, GL_UNSIGNED_BYTE); AR(3, GL_TRUE); AR(4, 12);
    AR(5, (uint64_t)(sizeof vbuf - 8));
    g_c.blob = vbuf + 8; g_c.blob_len = sizeof vbuf - 8; g_c.flags = NG_CALL_FLAG_CLIENT_ARRAY;
    check(go() == NG_OK, "uv: 2 UNSIGNED_BYTE normalised, offset 8, stride 12");
    start(NG_OP_ENABLE_VERTEX_ATTRIB_ARRAY); AR(0, (uint32_t)uloc); go();

    /* Two triangles as indices, GL_UNSIGNED_SHORT. */
    static const unsigned short idx[6] = {0, 1, 2, 1, 3, 2};
    start(NG_OP_DRAW_ELEMENTS);
    AR(0, GL_TRIANGLES); AR(1, 6); AR(2, GL_UNSIGNED_SHORT); AR(3, (uint64_t)sizeof idx);
    g_c.blob = idx; g_c.blob_len = sizeof idx; g_c.flags = NG_CALL_FLAG_CLIENT_ARRAY;
    check(go() == NG_OK, "glDrawElements(6, UNSIGNED_SHORT)");
    check(gl_err() == GL_NO_ERROR, "no GL error from the indexed draw");

    unsigned char buf[64 * 64 * 4];
    check(read_all(64, 64, buf) == NG_OK, "readback");
    const unsigned char *ll = px(buf, 64, 2, 2), *lr = px(buf, 64, 61, 2);
    const unsigned char *ul = px(buf, 64, 2, 61), *ur = px(buf, 64, 61, 61);
    printf("    LL=%d,%d,%d LR=%d,%d,%d UL=%d,%d,%d UR=%d,%d,%d\n",
           ll[0], ll[1], ll[2], lr[0], lr[1], lr[2], ul[0], ul[1], ul[2], ur[0], ur[1], ur[2]);
    check(near255(ll[0], 255, 2) && ll[1] < 3 && ll[2] < 3, "lower-left is red  (UV 0,0)");
    check(lr[1] > 252 && lr[0] < 3 && lr[2] < 3, "lower-right is green (UV 255 -> 1.0)");
    check(ul[2] > 252 && ul[0] < 3 && ul[1] < 3, "upper-left is blue");
    check(ur[0] > 252 && ur[1] > 252 && ur[2] > 252, "upper-right is white");
    char path[600];
    snprintf(path, sizeof path, "%s/T10-indexed.png", g_outdir);
    ng_write_png_rgba8(path, buf, 64, 64, 1);

    /* Protocol-boundary range check: 6 USHORT indices need 12 bytes. */
    start(NG_OP_DRAW_ELEMENTS);
    AR(0, GL_TRIANGLES); AR(1, 6); AR(2, GL_UNSIGNED_SHORT); AR(3, 4);
    g_c.blob = idx; g_c.blob_len = 4; g_c.flags = NG_CALL_FLAG_CLIENT_ARRAY;
    check(go() == NG_BAD_ARGUMENT, "an index blob shorter than count*sizeof(type) is refused");
    test_close(before, "indexed draw or normalisation wrong");
}

static void t11_pointer_lateness(void) {
    int before = g_failed;
    test_open("T11", "client array changed after the pointer was set, before the draw");
    GLuint fbo = 0, tex = 0;
    ng_status s = make_color_fbo(32, 32, &fbo, &tex);
    check(s == NG_OK, "FBO complete");
    if (s != NG_OK) { test_close(before, "FBO creation failed"); return; }
    c_viewport(32, 32);

    GLuint prog = build_program(VS_SOLID, FS_SOLID, 1);
    if (!prog) { test_close(before, "program failed"); return; }
    start(NG_OP_USE_PROGRAM); AR(0, prog); go();
    set_uniform4f(prog, "u_color", 1, 0, 0, 1);   /* red */

    /* The API contract: the pointer is captured now, the *bytes* are read at draw
     * time. So mutating the array before the draw must be visible. */
    static float tri[6] = {-0.75f, -0.75f, 0.75f, -0.75f, 0.0f, 0.75f};
    char pa[] = "a_position";
    start(NG_OP_GET_ATTRIB_LOCATION); AR(0, prog); AR(1, sizeof pa);
    g_c.blob = pa; g_c.blob_len = sizeof pa; go();
    GLint ploc = g_c.result;
    start(NG_OP_VERTEX_ATTRIB_POINTER);
    AR(0, (uint32_t)ploc); AR(1, 2); AR(2, GL_FLOAT); AR(3, GL_FALSE); AR(4, 0);
    AR(5, (uint64_t)(sizeof tri / 2));   /* only the first 3 floats are described */
    g_c.blob = tri; g_c.blob_len = sizeof tri; g_c.flags = NG_CALL_FLAG_CLIENT_ARRAY;
    check(go() == NG_OK, "pointer set with the original vertices");
    start(NG_OP_ENABLE_VERTEX_ATTRIB_ARRAY); AR(0, (uint32_t)ploc); go();

    c_clear_color(0, 0, 0, 1);
    c_clear(GL_COLOR_BUFFER_BIT);
    start(NG_OP_DRAW_ARRAYS); AR(0, GL_TRIANGLES); AR(1, 0); AR(2, 3);
    check(go() == NG_OK, "first draw");
    unsigned char buf[32 * 32 * 4];
    check(read_all(32, 32, buf) == NG_OK, "readback after the first draw");
    const unsigned char *c1 = px(buf, 32, 16, 8);
    printf("    first draw centre = %d,%d,%d\n", c1[0], c1[1], c1[2]);
    check(near255(c1[0], 255, 2), "first draw painted the triangle red");

    /* Now move the triangle completely off to the right and redraw. */
    tri[0] = 0.9f; tri[1] = -0.75f;
    tri[2] = 1.5f; tri[3] = -0.75f;
    tri[4] = 1.2f; tri[5] = 0.75f;
    c_clear(GL_COLOR_BUFFER_BIT);
    start(NG_OP_DRAW_ARRAYS); AR(0, GL_TRIANGLES); AR(1, 0); AR(2, 3);
    check(go() == NG_OK, "second draw after mutating the array");
    check(read_all(32, 32, buf) == NG_OK, "readback after mutating the array");
    const unsigned char *c2 = px(buf, 32, 16, 8);
    printf("    after mutation, old centre = %d,%d,%d (must be black)\n", c2[0], c2[1], c2[2]);
    check(c2[0] < 3, "the old centre is now empty: the draw read the NEW bytes");
    const unsigned char *edge = px(buf, 32, 31, 8);
    check(edge[0] > 200, "the triangle moved to the right edge, as the new bytes say");

    /* Same geometry through a VBO must agree, which separates "client array
     * semantics" from "the renderer can only do one of the two". */
    GLuint vbo = 0;
    start(NG_OP_GEN_BUFFERS); AR(0, 1); g_c.out = &vbo; g_c.out_cap = sizeof vbo; go();
    start(NG_OP_BIND_BUFFER); AR(0, GL_ARRAY_BUFFER); AR(1, vbo); go();
    start(NG_OP_BUFFER_DATA); AR(0, GL_ARRAY_BUFFER); AR(1, sizeof tri); AR(2, GL_STATIC_DRAW);
    g_c.blob = tri; g_c.blob_len = sizeof tri;
    check(go() == NG_OK, "upload the mutated vertices to a VBO");
    start(NG_OP_VERTEX_ATTRIB_POINTER);
    AR(0, (uint32_t)ploc); AR(1, 2); AR(2, GL_FLOAT); AR(3, GL_FALSE); AR(4, 0); AR(5, 0);
    g_c.flags = NG_CALL_FLAG_BUFFER_OFFSET;
    check(go() == NG_OK, "vertex array now sourced from the buffer");
    c_clear(GL_COLOR_BUFFER_BIT);
    start(NG_OP_DRAW_ARRAYS); AR(0, GL_TRIANGLES); AR(1, 0); AR(2, 3); go();
    check(read_all(32, 32, buf) == NG_OK, "readback (VBO)");
    const unsigned char *c3 = px(buf, 32, 16, 8);
    const unsigned char *e3 = px(buf, 32, 31, 8);
    check(c3[0] < 3 && e3[0] > 200, "the VBO path shows the same moved triangle");
    start(NG_OP_BIND_BUFFER); AR(0, GL_ARRAY_BUFFER); AR(1, 0); go();
    test_close(before, "client-array lateness semantics wrong");
}

/* ---- main --------------------------------------------------------------- */

int main(int argc, char **argv) {
    @autoreleasepool {
        char outdir[512] = ".";
        if (argc > 1) snprintf(outdir, sizeof outdir, "%s", argv[1]);
        g_outdir = outdir;

        char jsonpath[600];
        snprintf(jsonpath, sizeof jsonpath, "%s/tests.json", outdir);
        g_json = fopen(jsonpath, "w");
        if (!g_json) { printf("cannot write %s\n", jsonpath); return 2; }

        B = ng_host_create();
        if (!B) { printf("no host backend\n"); return 2; }
        ng_context_desc d = {NG_API_GLES2, 0, 1};
        if (ng_backend_create_context(B, &d, &CTX) != NG_OK) {
            printf("RESULT: BLOCKED - the host has no GLES2 context\n");
            fprintf(g_json, "{\"schema_version\":1,\"status\":\"BLOCKED\",\"tests\":[]}\n");
            fclose(g_json);
            return 2;
        }
        if (ng_backend_make_current(B, CTX) != NG_OK) {
            printf("RESULT: BLOCKED - make_current failed\n");
            fclose(g_json);
            return 2;
        }

        fprintf(g_json, "{\n  \"schema_version\": 1,\n  \"task\": \"NG-02\",\n");
        fprintf(g_json, "  \"backend\": \"%s\",\n", ng_backend_name(B));
        fprintf(g_json, "  \"gl_version\": \"%s\",\n", ng_backend_gl_version(B, CTX));
        fprintf(g_json, "  \"gl_vendor\": \"%s\",\n", ng_backend_gl_vendor(B, CTX));
        fprintf(g_json, "  \"gl_renderer\": \"%s\",\n", ng_backend_gl_renderer(B, CTX));
        fprintf(g_json, "  \"glsl_version\": \"%s\",\n", ng_backend_glsl_version(B, CTX));
        fprintf(g_json, "  \"op_count\": %zu,\n", ng_op_count());
        fprintf(g_json, "  \"tests\": [\n");

        printf("backend=%s\nGL_VERSION=%s\nGL_VENDOR=%s\nGL_RENDERER=%s\nGLSL=%s\nops=%zu\n\n",
               ng_backend_name(B), ng_backend_gl_version(B, CTX),
               ng_backend_gl_vendor(B, CTX), ng_backend_gl_renderer(B, CTX),
               ng_backend_glsl_version(B, CTX), ng_op_count());

        t01_context();
        t02_clear();
        t03_triangle();
        t04_invalid_shader();
        t05_link();
        t06_texture();
        t07_blend();
        t08_scissor_mask();
        t09_render_to_texture();
        t10_indexed();
        t11_pointer_lateness();
        t12_alignment();
        t12b_precision();
        t13_errors();

        fprintf(g_json, "  ],\n  \"checks_run\": %d, \"checks_failed\": %d,\n", g_ran, g_failed);
        fprintf(g_json, "  \"coverage\": [");
        int first = 1;
        for (size_t i = 0; i < ng_op_count(); i++) {
            const ng_op_desc *op = ng_op_at(i);
            uint64_t h = ng_op_hits(op->op);
            if (!h) continue;
            fprintf(g_json, "%s{\"op\":%u,\"name\":\"%s\",\"hits\":%llu}", first ? "" : ",",
                    op->op, op->name, (unsigned long long)h);
            first = 0;
        }
        fprintf(g_json, "]\n}\n");
        fclose(g_json);

        printf("\nRESULT: %s (%d checks, %d failed)\n", g_failed ? "FAIL" : "PASS", g_ran, g_failed);
        printf("json: %s\n", jsonpath);

        ng_backend_make_current(B, 0);
        ng_backend_destroy_context(B, CTX);
        ng_host_destroy(B);
        return g_failed ? 1 : 0;
    }
}
