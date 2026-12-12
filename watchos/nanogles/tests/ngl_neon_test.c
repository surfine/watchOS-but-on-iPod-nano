/* ngl_neon_test.c - the NEON bilinear path (sw/ngl.c sample_level, D-032) produces exactly
 * the bits of the scalar code.
 * Two checks per scene: every NEON call is recomputed by the scalar code and compared as
 * floats (ngl_neon_check), and the frame read back with NEON on equals the frame with it off.
 * Reuses the scenes of ngl_ctex_test.c (face quad 314->241, random triangles, repeat and
 * clamp, blending, nearest, an incomplete texture, a 7x5 repeat texture) and a shader that
 * is not colour x texture.
 * Build/run: tests/run-ngl-neon-test.sh (-ffp-contract=off: like the armv7k guest build,
 * where clang emits no fused multiply-add) */
#define main ctex_main
#include "ngl_ctex_test.c"
#undef main
extern int ngl_neon_disable, ngl_neon_check;
extern void (*ngl_neon_report)(int what, int same);
extern unsigned long ngl_neon_fallback;
static long nsame[2], ndiff[2];
static void report(int what, int same) { if (same) nsame[what]++; else ndiff[what]++; }
static const char *FS_V8 = "precision mediump float; uniform sampler2D s; varying vec2 uv; varying vec4 col;"
                           "void main(){ gl_FragColor = col * texture2D(s, uv) + vec4(uv, uv.yx) * 0.25; }";

int main(void) {
    ngl_ctx *c = ngl_create(NULL); ngl_make_current(c);
    unsigned fb, rb;
    ngl_glGenFramebuffers(1, &fb); ngl_glBindFramebuffer(GL_FRAMEBUFFER, fb);
    ngl_glGenRenderbuffers(1, &rb); ngl_glBindRenderbuffer(GL_RENDERBUFFER, rb);
    ngl_glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8_OES, W, H);
    ngl_glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb);
    ngl_glViewport(0, 0, W, H);
    for (int a = 0; a < 3; a++) ngl_glEnableVertexAttribArray((unsigned)a);
    ngl_neon_report = report;

    unsigned pr[4] = { prog(FS_CT), prog(FS_TC), prog(FS_NO), prog(FS_V8) };
    static uint8_t A[W * H * 4], B[W * H * 4];
    struct { int tw, th, filt, wrap, blend, inc; } cs[] = {
        { 314, 314, GL_LINEAR, GL_CLAMP_TO_EDGE, 0, 0 },
        { 314, 314, GL_LINEAR, GL_CLAMP_TO_EDGE, 1, 0 },
        { 64, 32, GL_LINEAR, GL_REPEAT, 2, 0 },
        { 50, 70, GL_NEAREST, GL_CLAMP_TO_EDGE, 0, 0 },
        { 64, 64, GL_LINEAR, GL_REPEAT, 1, 1 },
        { 7, 5, GL_LINEAR, GL_REPEAT, 0, 0 },
    };
    int ncase = (int)(sizeof cs / sizeof cs[0]);
    for (int p = 0; p < 4; p++) for (int i = 0; i < ncase; i++) {
        unsigned seed = 2000u + (unsigned)(p * 10 + i);
        ngl_neon_disable = 1; ngl_neon_check = 0;
        scene(A, pr[p], cs[i].tw, cs[i].th, cs[i].filt, cs[i].wrap, cs[i].blend, cs[i].inc, seed);
        ngl_neon_disable = 0; ngl_neon_check = 2000000000;
        scene(B, pr[p], cs[i].tw, cs[i].th, cs[i].filt, cs[i].wrap, cs[i].blend, cs[i].inc, seed);
        long diff = 0, lit = 0; for (int k = 0; k < W * H * 4; k++) { diff += A[k] != B[k]; lit += A[k] != 0; }
        printf("%s program %d case %d: %ld bytes differ\n", diff == 0 && lit > 0 ? "ok  " : "FAIL", p, i, diff);
        if (diff || !lit) failed++;
    }
    /* coverage: almost every bilinear call in these scenes is inside the guard; a slip that
     * sends ordinary samples to the scalar code still renders right, so it is caught here */
    printf("neonchk bilinear: %ld same, %ld differ; scalar fallback %lu\n", nsame[0], ndiff[0], ngl_neon_fallback);
    if (ndiff[0] || ndiff[1] || nsame[0] < 100000 || ngl_neon_fallback * 100 > (unsigned long)nsame[0]) failed++;
    printf("RESULT: %s (%d failed)\n", failed ? "FAIL" : "PASS", failed);
    return failed != 0;
}
