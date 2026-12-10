/* ng_selftest.c — runs the NanoGLES software path ON THE TARGET ARCHITECTURE.
 *
 * Work order §15.1 asks for exactly this before any guest integration: compile the
 * portable software path for armv7k, load it in the guest, and get a real
 * clear/triangle/readback out of it. Everything here is the same code the native
 * tests exercise; nothing is guest-specific except the reporting.
 *
 * No stdio and no allocation of its own: results are formatted into the caller's
 * buffer so this can run on a probe thread inside a real process.
 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "ng_backend.h"
#include "ng_checked.h"
#include "ng_ops.h"
#include "ng_soft.h"
#include "ng_surface.h"

/* libSystem entry points the shim already links against. */
extern int open(const char *, ...);
extern long write(int, const void *, unsigned long);
extern int close(int);

#define ST_FBO 0x8D40u
#define ST_ATTACH0 0x8CE0u
#define ST_TEX2D 0x0DE1u
#define ST_COLOR_BIT 0x4000u
#define ST_COMPLETE 0x8CD5u

static void app(char *o, size_t cap, size_t *n, const char *s) {
    while (s && *s && *n + 1 < cap) o[(*n)++] = *s++;
    o[*n] = 0;
}
static void appi(char *o, size_t cap, size_t *n, long v) {
    char t[24]; int k = 0; unsigned long u;
    if (v < 0) { app(o, cap, n, "-"); u = (unsigned long)(-v); } else u = (unsigned long)v;
    if (!u) t[k++] = '0';
    while (u && k < 23) { t[k++] = (char)('0' + (u % 10)); u /= 10; }
    while (k--) app(o, cap, n, (char[2]){t[k], 0});
}

static const char VS[] =
    "attribute vec2 a_position;\n"
    "void main() { gl_Position = vec4(a_position, 0.0, 1.0); }\n";
static const char FS[] =
    "precision mediump float;\n"
    "uniform vec4 u_color;\n"
    "void main() { gl_FragColor = u_color; }\n";

int ng_guest_selftest(char *out, size_t cap) {
    size_t n = 0;
    int failed = 0;
    const char *first = NULL;
    static char vslog[128], fslog[128];
    vslog[0] = fslog[0] = 0;
    ng_backend *B = ng_soft_create();
    ng_id C = 0;
    ng_context_desc d = {NG_API_GLES2, 0, 1};
    if (!B) { app(out, cap, &n, "backend=null"); return 1; }
    if (ng_backend_create_context(B, &d, &C) != NG_OK) { app(out, cap, &n, "ctx=fail"); return 1; }

    ng_gl_call c;
    ng_id tex = 0, fbo = 0;
#define S(OPX) do { const uint16_t op_ = (uint16_t)(OPX); memset(&c, 0, sizeof c); c.op = op_; { const ng_op_desc *dd = ng_op_lookup(op_); c.argc = dd ? dd->argc : 0; } } while (0)
#define G() ng_backend_gl_call(B, C, &c)
#define A(i, v) (c.arg[i] = (ng_arg)(unsigned long)(v))
#define AF(i, v) (c.arg[i] = ng_f32((float)(v)))

    S(NG_OP_GEN_TEXTURES); A(0, 1); c.out = &tex; c.out_cap = sizeof tex; if (G() != NG_OK) failed++;
    S(NG_OP_BIND_TEXTURE); A(0, ST_TEX2D); A(1, tex); if (G() != NG_OK) failed++;
    S(NG_OP_TEX_IMAGE_2D);
    A(0, ST_TEX2D); A(1, 0); A(2, NG_GL_RGBA); A(3, 16); A(4, 16);
    A(5, 0); A(6, NG_GL_RGBA); A(7, NG_GL_UNSIGNED_BYTE); A(8, 0);
    if (G() != NG_OK) failed++;
    S(NG_OP_GEN_FRAMEBUFFERS); A(0, 1); c.out = &fbo; c.out_cap = sizeof fbo; if (G() != NG_OK) failed++;
    S(NG_OP_BIND_FRAMEBUFFER); A(0, ST_FBO); A(1, fbo); if (G() != NG_OK) failed++;
    S(NG_OP_FRAMEBUFFER_TEXTURE_2D);
    A(0, ST_FBO); A(1, ST_ATTACH0); A(2, ST_TEX2D); A(3, tex); A(4, 0); if (G() != NG_OK) failed++;
    S(NG_OP_CHECK_FRAMEBUFFER_STATUS); A(0, ST_FBO); if (G() != NG_OK) failed++;
    if (c.result != (int32_t)ST_COMPLETE) { failed++; if (!first) first = "fbo-incomplete"; }
    S(NG_OP_VIEWPORT); A(0, 0); A(1, 0); A(2, 16); A(3, 16); if (G() != NG_OK) failed++;

    /* clear red and read it back */
    S(NG_OP_CLEAR_COLOR); AF(0, 1); AF(1, 0); AF(2, 0); AF(3, 1); if (G() != NG_OK) failed++;
    S(NG_OP_CLEAR); A(0, ST_COLOR_BIT); if (G() != NG_OK) failed++;
    unsigned char px[16 * 16 * 4];
    S(NG_OP_READ_PIXELS); A(0, 0); A(1, 0); A(2, 16); A(3, 16);
    A(4, NG_GL_RGBA); A(5, NG_GL_UNSIGNED_BYTE);
    c.out = px; c.out_cap = sizeof px; if (G() != NG_OK) failed++;
    if (!(px[0] == 255 && px[1] == 0 && px[2] == 0 && px[3] == 255)) { failed++; if (!first) first = "clear-readback"; }

    /* shaders, program, triangle, readback */
    S(NG_OP_CREATE_SHADER); A(0, 0x8B31); if (G() != NG_OK) failed++;
    ng_id vs = (ng_id)c.result;
    S(NG_OP_SHADER_SOURCE); A(0, vs); A(1, sizeof VS); c.blob = VS; c.blob_len = sizeof VS;
    if (G() != NG_OK) failed++;
    S(NG_OP_COMPILE_SHADER); A(0, vs); if (G() != NG_OK) failed++;
    S(NG_OP_GET_SHADER_IV); A(0, vs); A(1, 0x8B81);
    { int32_t ok = 0; c.out = &ok; c.out_cap = sizeof ok; G();
      if (!ok) { failed++; if (!first) { first = "vertex compile"; }
                 S(NG_OP_GET_SHADER_INFO_LOG); A(0, vs); c.out = vslog; c.out_cap = sizeof vslog - 1; G(); } }
    S(NG_OP_CREATE_SHADER); A(0, 0x8B30); G();
    ng_id fs = (ng_id)c.result;
    S(NG_OP_SHADER_SOURCE); A(0, fs); A(1, sizeof FS); c.blob = FS; c.blob_len = sizeof FS; G();
    S(NG_OP_COMPILE_SHADER); A(0, fs); G();
    S(NG_OP_GET_SHADER_IV); A(0, fs); A(1, 0x8B81);
    { int32_t ok = 0; c.out = &ok; c.out_cap = sizeof ok; G();
      if (!ok) { failed++; if (!first) { first = "fragment compile"; }
                 S(NG_OP_GET_SHADER_INFO_LOG); A(0, fs); c.out = fslog; c.out_cap = sizeof fslog - 1; G(); } }
    S(NG_OP_CREATE_PROGRAM); G();
    ng_id prog = (ng_id)c.result;
    S(NG_OP_ATTACH_SHADER); A(0, prog); A(1, vs); G();
    S(NG_OP_ATTACH_SHADER); A(0, prog); A(1, fs); G();
    S(NG_OP_LINK_PROGRAM); A(0, prog); G();
    S(NG_OP_GET_PROGRAM_IV); A(0, prog); A(1, 0x8B82);
    { int32_t ok = 0; c.out = &ok; c.out_cap = sizeof ok; G();
      if (!ok) { failed++; if (!first) first = "link";
                 S(NG_OP_GET_PROGRAM_INFO_LOG); A(0, prog); c.out = vslog; c.out_cap = sizeof vslog - 1; G(); } }
    S(NG_OP_USE_PROGRAM); A(0, prog); G();
    S(NG_OP_UNIFORM4F); A(0, 0); AF(1, 0); AF(2, 1); AF(3, 0); AF(4, 1); G();

    S(NG_OP_CLEAR_COLOR); AF(0, 0); AF(1, 0); AF(2, 0); AF(3, 1); G();
    S(NG_OP_CLEAR); A(0, ST_COLOR_BIT); G();
    static const float tri[6] = {-0.75f, -0.75f, 0.75f, -0.75f, 0.0f, 0.75f};
    S(NG_OP_VERTEX_ATTRIB_POINTER);
    A(0, 0); A(1, 2); A(2, NG_GL_FLOAT); A(3, 0); A(4, 0); A(5, sizeof tri);
    c.blob = tri; c.blob_len = sizeof tri; c.flags = NG_CALL_FLAG_CLIENT_ARRAY; G();
    S(NG_OP_ENABLE_VERTEX_ATTRIB_ARRAY); A(0, 0); G();
    S(NG_OP_DRAW_ARRAYS); A(0, 0x0004); A(1, 0); A(2, 3);
    ng_status ds = G();
    if (ds != NG_OK) { failed++; if (!first) first = "draw"; }
    int drawn = c.result;

    S(NG_OP_READ_PIXELS); A(0, 0); A(1, 0); A(2, 16); A(3, 16);
    A(4, NG_GL_RGBA); A(5, NG_GL_UNSIGNED_BYTE);
    c.out = px; c.out_cap = sizeof px; if (G() != NG_OK) failed++;
    const unsigned char *mid = px + ((size_t)8 * 16 + 8) * 4;
    int centre_green = (mid[0] == 0 && mid[1] == 255 && mid[2] == 0 && mid[3] == 255);
    if (!centre_green) { failed++; if (!first) first = "triangle-pixel"; }

    app(out, cap, &n, "soft-selftest first=");
    app(out, cap, &n, first ? first : "none");
    app(out, cap, &n, " vslog='"); app(out, cap, &n, vslog);
    app(out, cap, &n, "' fslog='"); app(out, cap, &n, fslog);
    app(out, cap, &n, "' ");
    /* Surface path on the target: present the frame we just drew and let a
     * consumer read it back through ng_surface's own contract. */
    {
        ng_surface *sf = NULL;
        ng_surface_desc sd = {16, 16, NG_SURF_RGBA8, 0};
        int surf_fail = 0;
        if (ng_surface_create(&sd, &sf) != NG_OK) surf_fail = 1;
        if (!surf_fail && ng_surface_blit(sf, px, 16 * 4, 16, 16, 1) != NG_OK) surf_fail = 2;
        uint32_t gen = 0;
        if (!surf_fail && ng_surface_present(sf, &gen) != NG_OK) surf_fail = 3;
        const void *fr = NULL; uint32_t fg = 0, fstride = 0;
        if (!surf_fail && ng_surface_front(sf, &fr, &fstride, &fg) != NG_OK) surf_fail = 4;
        if (!surf_fail) {
            /* consumer (8,7) must be the triangle's green centre, exactly once flipped */
            const unsigned char *cp = (const unsigned char *)fr + (size_t)(15 - 8) * fstride + 8 * 4;
            if (!(cp[1] > 250 && cp[0] < 5)) surf_fail = 5;
        }
        /* surf_fail is 0 on success; counting !surf_fail as a failure would report
         * a passing surface path as broken. */
        if (surf_fail) failed++;
        app(out, cap, &n, "surface-present=");
        appi(out, cap, &n, surf_fail ? -(long)surf_fail : 1);
        app(out, cap, &n, " ");
        ng_surface_destroy(sf);
    }

    /* Write the actual rendered image to the guest filesystem. A count in a log can
     * be produced by a stub; a byte-for-byte image file cannot. */
    {
        int fd = open("/var/mobile/ng_selftest.rgba", 0x0201 /* O_WRONLY|O_CREAT */, 0644);
        if (fd >= 0) {
            write(fd, px, (unsigned long)sizeof px);
            close(fd);
            app(out, cap, &n, "image=written ");
        } else {
            app(out, cap, &n, "image=unavailable ");
        }
    }

    app(out, cap, &n, "soft-selftest: ");
    appi(out, cap, &n, failed); app(out, cap, &n, " failed, triangle pixels=");
    appi(out, cap, &n, (long)drawn);
    app(out, cap, &n, ", centre=");
    appi(out, cap, &n, mid[0]); app(out, cap, &n, ",");
    appi(out, cap, &n, mid[1]); app(out, cap, &n, ",");
    appi(out, cap, &n, mid[2]);
    ng_backend_destroy_context(B, C);
    ng_soft_destroy(B);
    return failed;
#undef S
#undef G
#undef A
#undef AF
}
