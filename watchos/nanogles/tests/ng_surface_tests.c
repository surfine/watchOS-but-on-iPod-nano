/* ng_surface_tests.c — the surface ownership/generation contract. */
#include <stdio.h>
#include <string.h>
#include "ng_surface.h"
#include "ng_backend.h"
#include "ng_ops.h"
#include "ng_soft.h"
#include "ng_checked.h"

static int g_ran, g_failed;
static void check(int c, const char *w) {
    printf("  %-62s %s\n", w, c ? "OK" : "FAIL"); g_ran++; if (!c) g_failed++;
}

int main(void) {
    printf("== NanoGLES surface contract ==\n\n");
    ng_surface *s = NULL;
    ng_surface_desc d = {240, 432, NG_SURF_RGBA8, 0};

    printf("[S01] creation and geometry\n");
    check(ng_surface_create(&d, &s) == NG_OK && s, "240x432 RGBA8 surface created");
    uint32_t w=0,h=0,st=0;
    check(ng_surface_dims(s,&w,&h,&st) == NG_OK && w==240 && h==432 && st==960,
          "geometry is 240x432 with a 960-byte stride (240x4)");
    ng_surface_desc badf = {16,16,999,0};
    ng_surface *tmp = NULL;
    check(ng_surface_create(&badf,&tmp) == NG_UNSUPPORTED, "an unsupported format is refused");
    ng_surface_desc bads = {16,16,NG_SURF_RGBA8,8};
    check(ng_surface_create(&bads,&tmp) == NG_BAD_ARGUMENT, "a stride below width*4 is refused");

    printf("[S02] present requires a drawn frame\n");
    uint32_t gen = 0;
    check(ng_surface_present(s,&gen) == NG_BAD_ARGUMENT, "present before drawing is refused");
    void *back = NULL;
    check(ng_surface_back(s,&back,&st) == NG_OK && back, "back buffer acquired");
    const void *front = NULL; uint32_t fg = 0;
    check(ng_surface_front(s,&front,&st,&fg) == NG_BAD_ARGUMENT, "no front buffer before the first present");

    printf("[S03] present advances the generation and swaps buffers\n");
    uint32_t g0 = ng_surface_generation(s);
    check(ng_surface_present(s,&gen) == NG_OK, "first present succeeds");
    check(gen == g0 + 1, "the generation advanced by one");
    check(ng_surface_front(s,&front,&st,&fg) == NG_OK && fg == gen, "the front reports the new generation");
    check(front == back, "the front is the buffer that was drawn");
    void *back2 = NULL;
    check(ng_surface_back(s,&back2,&st) == NG_OK && back2 != back, "the new back buffer is the other one");
    check(((unsigned char*)back2)[0] == 0, "the new back buffer starts cleared, not holding the old frame");

    printf("[S04] stale frames and acknowledgements\n");
    check(ng_surface_ack(s, gen) == NG_OK, "acknowledging the current generation succeeds");
    check(ng_surface_ack(s, gen + 100) == NG_BAD_ARGUMENT, "acknowledging a future generation is refused");
    check(ng_surface_ack(s, 1) == NG_BAD_ARGUMENT, "acknowledging backwards is refused");

    printf("[S05] resize invalidates in-flight frames\n");
    uint32_t before = ng_surface_generation(s);
    check(ng_surface_resize(s, 320, 480) == NG_OK, "resize to 320x480");
    check(ng_surface_generation(s) > before, "the generation advanced, so old frames are stale");
    check(ng_surface_front(s,&front,&st,&fg) == NG_BAD_ARGUMENT, "there is no front buffer after a resize");
    check(ng_surface_dims(s,&w,&h,&st) == NG_OK && w==320 && h==480 && st==1280, "geometry updated");

    printf("[S06] ownership is not faked\n");
    check(ng_surface_resize(s, 0, 10) == NG_BAD_ARGUMENT, "a zero dimension is refused");

    printf("[S07] a rendered image can only reach a surface by an explicit blit\n");
    check(ng_surface_resize(s, 4, 3) == NG_OK, "resize to 4x3 for the blit test");
    static unsigned char img[4 * 3 * 4];
    for (int y = 0; y < 3; y++)
        for (int x = 0; x < 4; x++) {
            unsigned char *p = img + (y * 4 + x) * 4;
            p[0] = (unsigned char)(x * 40); p[1] = (unsigned char)(y * 60);
            p[2] = 7; p[3] = 255;
        }
    check(ng_surface_blit(s, img, 16, 4, 3, 0) == NG_OK, "exact-size blit succeeds");
    uint32_t bg = 0;
    check(ng_surface_present(s, &bg) == NG_OK, "the blitted frame presents");
    const void *fr = NULL;
    check(ng_surface_front(s, &fr, &st, &fg) == NG_OK && fr, "consumer reads the front");
    const unsigned char *fp = (const unsigned char *)fr;
    check(fp[0] == img[0] && fp[1] == img[1], "top-left pixel matches the source");
    const unsigned char *last = fp + (2 * st) + 3 * 4;
    check(last[0] == img[(2 * 4 + 3) * 4] && last[1] == img[(2 * 4 + 3) * 4 + 1],
          "bottom-right pixel matches the source through the stride");
    check(ng_surface_blit(s, img, 16, 3, 3, 0) == NG_BAD_ARGUMENT, "a too-narrow source is refused");
    check(ng_surface_blit(s, img, 8, 4, 3, 0) == NG_BAD_ARGUMENT, "a source stride below width*4 is refused");
    check(ng_surface_blit(s, img, 16, 2, 3, 0) == NG_BAD_ARGUMENT,
          "a source smaller than the surface is refused, not clipped");

    {
        printf("[S08] end to end: software backend render -> blit -> present -> consumer\n");
        ng_backend *B = ng_soft_create();
        ng_id C = 0;
        ng_context_desc cd = {NG_API_GLES2, 0, 1};
        check(B && ng_backend_create_context(B, &cd, &C) == NG_OK, "software backend context");
        ng_gl_call c;
#define STARTX(o) do { memset(&c,0,sizeof c); c.op=(o); { const ng_op_desc *dd=ng_op_lookup(o); c.argc=dd?dd->argc:0; } } while (0)
#define AA(i,v) (c.arg[i] = (ng_arg)(uint64_t)(v))
#define AFX(i,v) (c.arg[i] = ng_f32((float)(v)))
#define GG() ng_backend_gl_call(B, C, &c)
        ng_id tex = 0, fbo = 0;
        STARTX(NG_OP_GEN_TEXTURES); AA(0,1); c.out=&tex; c.out_cap=sizeof tex; GG();
        STARTX(NG_OP_BIND_TEXTURE); AA(0,0x0DE1); AA(1,tex); GG();
        STARTX(NG_OP_TEX_IMAGE_2D);
        AA(0,0x0DE1); AA(1,0); AA(2,NG_GL_RGBA); AA(3,64); AA(4,64); AA(5,0);
        AA(6,NG_GL_RGBA); AA(7,NG_GL_UNSIGNED_BYTE); AA(8,0); GG();
        STARTX(NG_OP_GEN_FRAMEBUFFERS); AA(0,1); c.out=&fbo; c.out_cap=sizeof fbo; GG();
        STARTX(NG_OP_BIND_FRAMEBUFFER); AA(0,0x8D40); AA(1,fbo); GG();
        STARTX(NG_OP_FRAMEBUFFER_TEXTURE_2D);
        AA(0,0x8D40); AA(1,0x8CE0); AA(2,0x0DE1); AA(3,tex); AA(4,0); GG();
        STARTX(NG_OP_VIEWPORT); AA(0,0); AA(1,0); AA(2,64); AA(3,64); GG();
        STARTX(NG_OP_CLEAR_COLOR); AFX(0,0); AFX(1,0); AFX(2,0); AFX(3,1); GG();
        STARTX(NG_OP_CLEAR); AA(0,0x4000); GG();
        static const char VS[] = "attribute vec2 a_position;\nvoid main() { gl_Position = vec4(a_position, 0.0, 1.0); }\n";
        static const char FS[] = "precision mediump float;\nuniform vec4 u_color;\nvoid main() { gl_FragColor = u_color; }\n";
        STARTX(NG_OP_CREATE_SHADER); AA(0,0x8B31); GG(); ng_id vs=(ng_id)c.result;
        STARTX(NG_OP_SHADER_SOURCE); AA(0,vs); AA(1,sizeof VS); c.blob=VS; c.blob_len=sizeof VS; GG();
        STARTX(NG_OP_COMPILE_SHADER); AA(0,vs); GG();
        STARTX(NG_OP_CREATE_SHADER); AA(0,0x8B30); GG(); ng_id fs=(ng_id)c.result;
        STARTX(NG_OP_SHADER_SOURCE); AA(0,fs); AA(1,sizeof FS); c.blob=FS; c.blob_len=sizeof FS; GG();
        STARTX(NG_OP_COMPILE_SHADER); AA(0,fs); GG();
        STARTX(NG_OP_CREATE_PROGRAM); GG(); ng_id pr=(ng_id)c.result;
        STARTX(NG_OP_ATTACH_SHADER); AA(0,pr); AA(1,vs); GG();
        STARTX(NG_OP_ATTACH_SHADER); AA(0,pr); AA(1,fs); GG();
        STARTX(NG_OP_LINK_PROGRAM); AA(0,pr); GG();
        STARTX(NG_OP_USE_PROGRAM); AA(0,pr); GG();
        STARTX(NG_OP_UNIFORM4F); AA(0,0); AFX(1,0); AFX(2,1); AFX(3,0); AFX(4,1); GG();
        static const float tri[6] = {-0.75f,-0.75f, 0.75f,-0.75f, 0.0f,0.75f};
        STARTX(NG_OP_VERTEX_ATTRIB_POINTER);
        AA(0,0); AA(1,2); AA(2,NG_GL_FLOAT); AA(3,0); AA(4,0); AA(5,sizeof tri);
        c.blob=tri; c.blob_len=sizeof tri; c.flags=NG_CALL_FLAG_CLIENT_ARRAY; GG();
        STARTX(NG_OP_ENABLE_VERTEX_ATTRIB_ARRAY); AA(0,0); GG();
        STARTX(NG_OP_DRAW_ARRAYS); AA(0,0x0004); AA(1,0); AA(2,3);
        check(GG() == NG_OK, "software backend draws the triangle");
        static unsigned char px[64*64*4];
        STARTX(NG_OP_READ_PIXELS);
        AA(0,0); AA(1,0); AA(2,64); AA(3,64); AA(4,NG_GL_RGBA); AA(5,NG_GL_UNSIGNED_BYTE);
        c.out=px; c.out_cap=sizeof px;
        check(GG() == NG_OK, "backend readback");

        ng_surface *s2 = NULL;
        ng_surface_desc d2 = {64, 64, NG_SURF_RGBA8, 0};
        check(ng_surface_create(&d2, &s2) == NG_OK, "64x64 surface created");
        check(ng_surface_blit(s2, px, 64*4, 64, 64, 1) == NG_OK,
              "the rendered image is blitted (flipped once) into the surface");
        uint32_t g2 = 0;
        check(ng_surface_present(s2, &g2) == NG_OK, "presented");
        const void *front2 = NULL;
        uint32_t fg2 = 0, st2 = 0;
        check(ng_surface_front(s2, &front2, &st2, &fg2) == NG_OK && fg2 == g2,
              "consumer reads the presented generation");
        const unsigned char *c2 = (const unsigned char *)front2;
        const unsigned char *mid = c2 + ((size_t)20 * (st2/4) + 32) * 4;
        check(mid[1] > 250 && mid[0] < 5, "the consumer sees the triangle's green centre");
        const unsigned char *corner = c2;
        check(corner[0] < 5 && corner[1] < 5 && corner[2] < 5,
              "the consumer sees black at the corner, matching the clear");
        ng_surface_destroy(s2);
        ng_backend_destroy_context(B, C);
        ng_soft_destroy(B);
    }

    {
        printf("[S09] orientation: an asymmetric four-corner fixture\n");
        /* The solid triangle cannot prove orientation (it is horizontally
         * symmetric). A 2x2 texture over a full-screen quad gives four distinct
         * corner colours, so a wrong or missing row flip fails visibly. */
        ng_backend *B = ng_soft_create();
        ng_id C = 0;
        ng_context_desc cd = {NG_API_GLES2, 0, 1};
        ng_gl_call c2;
        check(B && ng_backend_create_context(B, &cd, &C) == NG_OK, "backend for the orientation test");
#define ST2(o) do { memset(&c2,0,sizeof c2); c2.op=(o); { const ng_op_desc *dd=ng_op_lookup(o); c2.argc=dd?dd->argc:0; } } while (0)
#define A2(i,v) (c2.arg[i] = (ng_arg)(uint64_t)(v))
#define F2(i,v) (c2.arg[i] = ng_f32((float)(v)))
#define G2() ng_backend_gl_call(B, C, &c2)
        ng_id t = 0, f = 0;
        ST2(NG_OP_GEN_TEXTURES); A2(0,1); c2.out=&t; c2.out_cap=sizeof t; G2();
        ST2(NG_OP_BIND_TEXTURE); A2(0,0x0DE1); A2(1,t); G2();
        ST2(NG_OP_TEX_IMAGE_2D);
        A2(0,0x0DE1); A2(1,0); A2(2,NG_GL_RGBA); A2(3,32); A2(4,32); A2(5,0);
        A2(6,NG_GL_RGBA); A2(7,NG_GL_UNSIGNED_BYTE); A2(8,0); G2();
        ST2(NG_OP_GEN_FRAMEBUFFERS); A2(0,1); c2.out=&f; c2.out_cap=sizeof f; G2();
        ST2(NG_OP_BIND_FRAMEBUFFER); A2(0,0x8D40); A2(1,f); G2();
        ST2(NG_OP_FRAMEBUFFER_TEXTURE_2D);
        A2(0,0x8D40); A2(1,0x8CE0); A2(2,0x0DE1); A2(3,t); A2(4,0); G2();
        ST2(NG_OP_VIEWPORT); A2(0,0); A2(1,0); A2(2,32); A2(3,32); G2();

        /* bottom row red, green; top row blue, white */
        static const unsigned char texels[16] = {255,0,0,255, 0,255,0,255,
                                                  0,0,255,255, 255,255,255,255};
        ng_id src = 0;
        ST2(NG_OP_GEN_TEXTURES); A2(0,1); c2.out=&src; c2.out_cap=sizeof src; G2();
        ST2(NG_OP_BIND_TEXTURE); A2(0,0x0DE1); A2(1,src); G2();
        ST2(NG_OP_TEX_IMAGE_2D);
        A2(0,0x0DE1); A2(1,0); A2(2,NG_GL_RGBA); A2(3,2); A2(4,2); A2(5,0);
        A2(6,NG_GL_RGBA); A2(7,NG_GL_UNSIGNED_BYTE); A2(8,sizeof texels);
        c2.blob=texels; c2.blob_len=sizeof texels; G2();

        static const char VS[] = "attribute vec2 a_position;\nattribute vec2 a_uv;\nvarying vec2 v_uv;\nvoid main() { gl_Position = vec4(a_position, 0.0, 1.0); v_uv = a_uv; }\n";
        static const char FSX[] = "precision mediump float;\nvarying vec2 v_uv;\nuniform sampler2D u_tex;\nuniform vec4 u_tint;\nvoid main() { gl_FragColor = texture2D(u_tex, v_uv) * u_tint; }\n";
        ST2(NG_OP_CREATE_SHADER); A2(0,0x8B31); G2(); ng_id vs=(ng_id)c2.result;
        ST2(NG_OP_SHADER_SOURCE); A2(0,vs); A2(1,sizeof VS); c2.blob=VS; c2.blob_len=sizeof VS; G2();
        ST2(NG_OP_COMPILE_SHADER); A2(0,vs); G2();
        ST2(NG_OP_CREATE_SHADER); A2(0,0x8B30); G2(); ng_id fsx=(ng_id)c2.result;
        ST2(NG_OP_SHADER_SOURCE); A2(0,fsx); A2(1,sizeof FSX); c2.blob=FSX; c2.blob_len=sizeof FSX; G2();
        ST2(NG_OP_COMPILE_SHADER); A2(0,fsx); G2();
        ST2(NG_OP_CREATE_PROGRAM); G2(); ng_id pr=(ng_id)c2.result;
        ST2(NG_OP_ATTACH_SHADER); A2(0,pr); A2(1,vs); G2();
        ST2(NG_OP_ATTACH_SHADER); A2(0,pr); A2(1,fsx); G2();
        ST2(NG_OP_LINK_PROGRAM); A2(0,pr); G2();
        int32_t lk = 0;
        ST2(NG_OP_GET_PROGRAM_IV); A2(0,pr); A2(1,0x8B82); c2.out=&lk; c2.out_cap=sizeof lk; G2();
        check(lk == 1, "textured program links");
        ST2(NG_OP_USE_PROGRAM); A2(0,pr); G2();
        ST2(NG_OP_UNIFORM1I); A2(0,2); A2(1,0); G2();              /* u_tex -> unit 0 */
        ST2(NG_OP_UNIFORM4F); A2(0,1); F2(1,1); F2(2,1); F2(3,1); F2(4,1); G2();
        static const float quad[24] = {-1,-1, 0,0,  1,-1, 1,0,  -1,1, 0,1,
                                        1,-1, 1,0,  1,1, 1,1,  -1,1, 0,1 };
        ST2(NG_OP_VERTEX_ATTRIB_POINTER);
        A2(0,0); A2(1,2); A2(2,NG_GL_FLOAT); A2(3,0); A2(4,16); A2(5,(uint64_t)sizeof quad);
        c2.blob=quad; c2.blob_len=sizeof quad; c2.flags=NG_CALL_FLAG_CLIENT_ARRAY; G2();
        ST2(NG_OP_ENABLE_VERTEX_ATTRIB_ARRAY); A2(0,0); G2();
        ST2(NG_OP_VERTEX_ATTRIB_POINTER);
        A2(0,1); A2(1,2); A2(2,NG_GL_FLOAT); A2(3,0); A2(4,16); A2(5,(uint64_t)(sizeof quad-8));
        c2.blob=(const unsigned char*)quad+8; c2.blob_len=sizeof quad-8;
        c2.flags=NG_CALL_FLAG_CLIENT_ARRAY; G2();
        ST2(NG_OP_ENABLE_VERTEX_ATTRIB_ARRAY); A2(0,1); G2();
        ST2(NG_OP_DRAW_ARRAYS); A2(0,0x0004); A2(1,0); A2(2,6);
        check(G2() == NG_OK, "textured quad drawn");

        static unsigned char img[32*32*4];
        ST2(NG_OP_READ_PIXELS);
        A2(0,0); A2(1,0); A2(2,32); A2(3,32); A2(4,NG_GL_RGBA); A2(5,NG_GL_UNSIGNED_BYTE);
        c2.out=img; c2.out_cap=sizeof img;
        check(G2() == NG_OK, "readback (GL orientation: row 0 is the bottom)");

        ng_surface *so = NULL;
        ng_surface_desc d3 = {32, 32, NG_SURF_RGBA8, 0};
        check(ng_surface_create(&d3, &so) == NG_OK, "32x32 surface");
        check(ng_surface_blit(so, img, 32*4, 32, 32, 1) == NG_OK, "blit with exactly one row flip");
        uint32_t g3 = 0;
        check(ng_surface_present(so, &g3) == NG_OK, "presented");
        const void *fr3 = NULL; uint32_t f3 = 0, st3 = 0;
        check(ng_surface_front(so, &fr3, &st3, &f3) == NG_OK, "consumer reads the front");
        const unsigned char *q = (const unsigned char *)fr3;
        const unsigned char *tl = q;                                        /* consumer (0,0)      */
        const unsigned char *tr = q + (31 * 4);                             /* consumer (31,0)     */
        const unsigned char *bl = q + (size_t)31 * st3;                     /* consumer (0,31)     */
        const unsigned char *br = q + (size_t)31 * st3 + 31 * 4;            /* consumer (31,31)    */
        printf("    consumer TL=%d,%d,%d TR=%d,%d,%d BL=%d,%d,%d BR=%d,%d,%d\n",
               tl[0],tl[1],tl[2], tr[0],tr[1],tr[2], bl[0],bl[1],bl[2], br[0],br[1],br[2]);
        /* With the rows flipped exactly once, the consumer's top-left is what GL
         * calls the upper-left: blue. Getting red here would mean the flip was
         * missing or doubled. */
        check(tl[2] > 250 && tl[0] < 5 && tl[1] < 5, "consumer top-left is blue");
        check(tr[0] > 250 && tr[1] > 250 && tr[2] > 250, "consumer top-right is white");
        check(bl[0] > 250 && bl[1] < 5 && bl[2] < 5, "consumer bottom-left is red");
        check(br[1] > 250 && br[0] < 5 && br[2] < 5, "consumer bottom-right is green");
        ng_surface_destroy(so);
        ng_backend_destroy_context(B, C);
        ng_soft_destroy(B);
    }

    ng_surface_destroy(s);
    printf("\nRESULT: %s (%d checks, %d failed)\n", g_failed?"FAIL":"PASS", g_ran, g_failed);
    return g_failed?1:0;
}
