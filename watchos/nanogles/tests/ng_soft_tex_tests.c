/* ng_soft_tex_tests.c — textured draw through the software backend.
 *
 * Draws the same 2x2-texture scene the host reference draws in T06 (nearest
 * filtering, clamp) and checks the four corner colours analytically. The PNG is
 * written so it can be diffed against the host's own T06 output.
 */
#include <stdio.h>
#include <string.h>

#include "ng_backend.h"
#include "ng_checked.h"
#include "ng_ops.h"
#include "ng_png.h"
#include "ng_soft.h"

#define T_FRAG 0x8B30u
#define T_VERT 0x8B31u
#define COMPILE 0x8B81u
#define LINK 0x8B82u
#define TRIANGLES 0x0004u
#define FBO 0x8D40u
#define ATTACH0 0x8CE0u
#define TEX2D 0x0DE1u
#define COLOR_BIT 0x4000u
#define MIN_FILTER 0x2801u

static ng_backend *B; static ng_id C; static ng_gl_call g_c;
static int g_ran, g_failed;
static const char *g_outdir = ".";

static void check(int cond, const char *what) {
    printf("  %-58s %s\n", what, cond ? "OK" : "FAIL");
    g_ran++; if (!cond) g_failed++;
}
static ng_gl_call *start(uint16_t op) {
    memset(&g_c,0,sizeof g_c); g_c.op=op;
    const ng_op_desc *d=ng_op_lookup(op); g_c.argc=d?d->argc:0; return &g_c;
}
#define AR(i,v) (g_c.arg[i]=(ng_arg)(uint64_t)(v))
#define ARF(i,v) (g_c.arg[i]=ng_f32((float)(v)))
static ng_status go(void){ return ng_backend_gl_call(B,C,&g_c); }

static const char *VS =
    "attribute vec2 a_position;\n"
    "attribute vec2 a_uv;\n"
    "varying vec2 v_uv;\n"
    "void main() { gl_Position = vec4(a_position, 0.0, 1.0); v_uv = a_uv; }\n";
static const char *FS =
    "precision mediump float;\n"
    "varying vec2 v_uv;\n"
    "uniform sampler2D u_tex;\n"
    "uniform vec4 u_tint;\n"
    "void main() { gl_FragColor = texture2D(u_tex, v_uv) * u_tint; }\n";

static ng_id mk(int type, const char *src, int *ok) {
    start(NG_OP_CREATE_SHADER); AR(0,(uint32_t)type); if (go()!=NG_OK) return 0;
    ng_id s=(ng_id)g_c.result;
    start(NG_OP_SHADER_SOURCE); AR(0,s); AR(1,strlen(src)+1);
    g_c.blob=src; g_c.blob_len=strlen(src)+1; go();
    start(NG_OP_COMPILE_SHADER); AR(0,s); go();
    start(NG_OP_GET_SHADER_IV); AR(0,s); AR(1,COMPILE); g_c.out=ok; g_c.out_cap=sizeof *ok; go();
    return s;
}

int main(int argc, char **argv) {
    if (argc > 1) g_outdir = argv[1];
    printf("== NanoGLES software backend: textured draw ==\n\n");
    B = ng_soft_create();
    ng_context_desc d = {NG_API_GLES2, 0, 1};
    check(B && ng_backend_create_context(B,&d,&C)==NG_OK, "backend and context");

    ng_id tex=0,fbo=0;
    start(NG_OP_GEN_TEXTURES); AR(0,1); g_c.out=&tex; g_c.out_cap=sizeof tex; go();
    start(NG_OP_BIND_TEXTURE); AR(0,TEX2D); AR(1,tex); go();
    start(NG_OP_TEX_IMAGE_2D);
    AR(0,TEX2D); AR(1,0); AR(2,NG_GL_RGBA); AR(3,64); AR(4,64);
    AR(5,0); AR(6,NG_GL_RGBA); AR(7,NG_GL_UNSIGNED_BYTE); AR(8,0);
    check(go()==NG_OK, "64x64 target texture");
    start(NG_OP_GEN_FRAMEBUFFERS); AR(0,1); g_c.out=&fbo; g_c.out_cap=sizeof fbo; go();
    start(NG_OP_BIND_FRAMEBUFFER); AR(0,FBO); AR(1,fbo); go();
    start(NG_OP_FRAMEBUFFER_TEXTURE_2D); AR(0,FBO); AR(1,ATTACH0); AR(2,TEX2D); AR(3,tex); AR(4,0); go();
    start(NG_OP_VIEWPORT); AR(0,0); AR(1,0); AR(2,64); AR(3,64); go();

    static const unsigned char texels[16] = {
        255,0,0,255,   0,255,0,255,
        0,0,255,255,   255,255,255,255};
    ng_id src=0;
    start(NG_OP_GEN_TEXTURES); AR(0,1); g_c.out=&src; g_c.out_cap=sizeof src; go();
    start(NG_OP_BIND_TEXTURE); AR(0,TEX2D); AR(1,src); go();
    start(NG_OP_TEX_IMAGE_2D);
    AR(0,TEX2D); AR(1,0); AR(2,NG_GL_RGBA); AR(3,2); AR(4,2);
    AR(5,0); AR(6,NG_GL_RGBA); AR(7,NG_GL_UNSIGNED_BYTE); AR(8,sizeof texels);
    g_c.blob=texels; g_c.blob_len=sizeof texels;
    check(go()==NG_OK, "2x2 source texture uploaded");

    int okv=0, okf=0;
    ng_id vs=mk(T_VERT,VS,&okv), fs=mk(T_FRAG,FS,&okf);
    check(okv, "vertex shader compiles"); check(okf, "fragment shader compiles");
    start(NG_OP_CREATE_PROGRAM); go(); ng_id prog=(ng_id)g_c.result;
    start(NG_OP_ATTACH_SHADER); AR(0,prog); AR(1,vs); go();
    start(NG_OP_ATTACH_SHADER); AR(0,prog); AR(1,fs); go();
    start(NG_OP_LINK_PROGRAM); AR(0,prog); go();
    int32_t linked=0;
    start(NG_OP_GET_PROGRAM_IV); AR(0,prog); AR(1,LINK); g_c.out=&linked; g_c.out_cap=sizeof linked; go();
    check(linked==1, "textured program links");
    if (!linked) { char l[256]={0}; start(NG_OP_GET_PROGRAM_INFO_LOG); AR(0,prog);
                   g_c.out=l; g_c.out_cap=sizeof l-1; go(); printf("    link log: %s\n", l); }

    start(NG_OP_USE_PROGRAM); AR(0,prog); go();
    start(NG_OP_UNIFORM1I); AR(0,2); AR(1,0); go();      /* u_tex location 2 -> unit 0 */
    start(NG_OP_UNIFORM4F); AR(0,1); ARF(1,1); ARF(2,1); ARF(3,1); ARF(4,1); go();

    static const float quad[24] = {
        -1,-1, 0,0,   1,-1, 1,0,   -1,1, 0,1,
         1,-1, 1,0,   1,1, 1,1,    -1,1, 0,1 };
    start(NG_OP_VERTEX_ATTRIB_POINTER);
    AR(0,0); AR(1,2); AR(2,NG_GL_FLOAT); AR(3,0); AR(4,16); AR(5,(uint64_t)sizeof quad);
    g_c.blob=quad; g_c.blob_len=sizeof quad; g_c.flags=NG_CALL_FLAG_CLIENT_ARRAY; go();
    start(NG_OP_ENABLE_VERTEX_ATTRIB_ARRAY); AR(0,0); go();
    start(NG_OP_VERTEX_ATTRIB_POINTER);
    AR(0,1); AR(1,2); AR(2,NG_GL_FLOAT); AR(3,0); AR(4,16); AR(5,(uint64_t)(sizeof quad-8));
    g_c.blob=(const unsigned char*)quad+8; g_c.blob_len=sizeof quad-8;
    g_c.flags=NG_CALL_FLAG_CLIENT_ARRAY; go();
    start(NG_OP_ENABLE_VERTEX_ATTRIB_ARRAY); AR(0,1); go();

    start(NG_OP_CLEAR_COLOR); ARF(0,0); ARF(1,0); ARF(2,0); ARF(3,1); go();
    start(NG_OP_CLEAR); AR(0,COLOR_BIT); go();
    start(NG_OP_DRAW_ARRAYS); AR(0,TRIANGLES); AR(1,0); AR(2,6);
    ng_status ds = go();
    check(ds == NG_OK, "textured glDrawArrays completes");
    printf("    pixels written: %d (viewport is 4096)\n", g_c.result);
    check(g_c.result == 4096,
          "a two-triangle quad writes exactly 4096 pixels (shared edge drawn once)");

    unsigned char px[64*64*4];
    start(NG_OP_READ_PIXELS);
    AR(0,0); AR(1,0); AR(2,64); AR(3,64); AR(4,NG_GL_RGBA); AR(5,NG_GL_UNSIGNED_BYTE);
    g_c.out=px; g_c.out_cap=sizeof px;
    check(go()==NG_OK, "readback");
#define PX(x,y) (px + ((size_t)(y)*64 + (x))*4)
    const unsigned char *ll=PX(2,2), *lr=PX(61,2), *ul=PX(2,61), *ur=PX(61,61);
    printf("    LL=%d,%d,%d LR=%d,%d,%d UL=%d,%d,%d UR=%d,%d,%d\n",
           ll[0],ll[1],ll[2],lr[0],lr[1],lr[2],ul[0],ul[1],ul[2],ur[0],ur[1],ur[2]);
    check(ll[0]>250 && ll[1]<5 && ll[2]<5, "lower-left is red");
    check(lr[1]>250 && lr[0]<5 && lr[2]<5, "lower-right is green");
    check(ul[2]>250 && ul[0]<5 && ul[1]<5, "upper-left is blue");
    check(ur[0]>250 && ur[1]>250 && ur[2]>250, "upper-right is white");

    printf("[E01] glDrawElements produces the same image as glDrawArrays\n");
    {
        static const unsigned short idx[6] = {0,1,2, 3,4,5};   /* the same two triangles */
        start(NG_OP_CLEAR_COLOR); ARF(0,0); ARF(1,0); ARF(2,0); ARF(3,1); go();
        start(NG_OP_CLEAR); AR(0,COLOR_BIT); go();
        start(NG_OP_DRAW_ELEMENTS);
        AR(0,TRIANGLES); AR(1,6); AR(2,0x1403 /* GL_UNSIGNED_SHORT */); AR(3,(uint64_t)sizeof idx);
        g_c.blob = idx; g_c.blob_len = sizeof idx; g_c.flags = NG_CALL_FLAG_CLIENT_ARRAY;
        ng_status es = go();
        check(es == NG_OK, "indexed draw completes");
        int ewritten = g_c.result;
        check(ewritten == 4096, "indexed quad covers exactly 4096 pixels");
        unsigned char ipx[64*64*4];
        start(NG_OP_READ_PIXELS);
        AR(0,0); AR(1,0); AR(2,64); AR(3,64); AR(4,NG_GL_RGBA); AR(5,NG_GL_UNSIGNED_BYTE);
        g_c.out = ipx; g_c.out_cap = sizeof ipx;
        check(go()==NG_OK, "readback of the indexed result");
        int same = 1;
        for (size_t k = 0; k < sizeof px; k++) if (ipx[k] != px[k]) { same = 0; break; }
        check(same, "indexed output is byte-identical to the non-indexed output");
        /* an index blob shorter than count*sizeof(type) must be refused */
        start(NG_OP_DRAW_ELEMENTS);
        AR(0,TRIANGLES); AR(1,6); AR(2,0x1403); AR(3,4);
        g_c.blob = idx; g_c.blob_len = 4; g_c.flags = NG_CALL_FLAG_CLIENT_ARRAY;
        check(go() == NG_BAD_ARGUMENT, "a short index blob is refused");
        /* an out-of-range index must fail rather than read stale memory */
        static const unsigned short bad_idx[3] = {0, 1, 99};
        start(NG_OP_DRAW_ELEMENTS);
        AR(0,TRIANGLES); AR(1,3); AR(2,0x1403); AR(3,(uint64_t)sizeof bad_idx);
        g_c.blob = bad_idx; g_c.blob_len = sizeof bad_idx; g_c.flags = NG_CALL_FLAG_CLIENT_ARRAY;
        check(go() == NG_BAD_ARGUMENT, "an out-of-range vertex index is refused");
    }

    char path[512];
    snprintf(path, sizeof path, "%s/soft-T06-texture.png", g_outdir);
    check(ng_write_png_rgba8(path, px, 64, 64, 1)==0, "wrote the textured PNG");

    ng_backend_destroy_context(B,C); ng_soft_destroy(B);
    printf("\nRESULT: %s (%d checks, %d failed)\n", g_failed?"FAIL":"PASS", g_ran, g_failed);
    return g_failed?1:0;
}
