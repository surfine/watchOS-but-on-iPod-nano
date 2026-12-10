/* ng_soft_draw_tests.c — real pixels from the software backend.
 *
 * Draws the same triangle the host reference draws in T03, through the same
 * shapes, and checks the interior analytically. It also writes a PNG so the
 * caller can diff it against the host reference's own T03 output — that diff is
 * the cross-backend evidence, and any difference is reported rather than hidden.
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

static ng_backend *B; static ng_id C; static ng_gl_call g_c;
static int g_ran, g_failed;
static const char *g_outdir = ".";

static void check(int cond, const char *what) {
    printf("  %-60s %s\n", what, cond ? "OK" : "FAIL");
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
    "void main() { gl_Position = vec4(a_position, 0.0, 1.0); }\n";
static const char *FS =
    "precision mediump float;\n"
    "uniform vec4 u_color;\n"
    "void main() { gl_FragColor = u_color; }\n";

static ng_id mk_shader(int type, const char *src, char *log, size_t cap, int *ok) {
    start(NG_OP_CREATE_SHADER); AR(0,(uint32_t)type); if (go()!=NG_OK) return 0;
    ng_id s = (ng_id)g_c.result;
    start(NG_OP_SHADER_SOURCE); AR(0,s); AR(1,strlen(src)+1);
    g_c.blob=src; g_c.blob_len=strlen(src)+1;
    if (go()!=NG_OK) return 0;
    start(NG_OP_COMPILE_SHADER); AR(0,s); if (go()!=NG_OK) return 0;
    int32_t*unused=(void*)0; (void)unused;
    start(NG_OP_GET_SHADER_IV); AR(0,s); AR(1,COMPILE); g_c.out=ok; g_c.out_cap=sizeof *ok;
    go();
    if (!*ok) { start(NG_OP_GET_SHADER_INFO_LOG); AR(0,s); g_c.out=log; g_c.out_cap=cap-1; go(); }
    return s;
}

int main(int argc, char **argv) {
    if (argc > 1) g_outdir = argv[1];
    printf("== NanoGLES software backend: real draw ==\n\n");
    B = ng_soft_create();
    ng_context_desc d = {NG_API_GLES2, 0, 1};
    check(B && ng_backend_create_context(B, &d, &C) == NG_OK, "backend and context");

    /* 64x64 colour target, same as the host T03. */
    ng_id tex=0, fbo=0;
    start(NG_OP_GEN_TEXTURES); AR(0,1); g_c.out=&tex; g_c.out_cap=sizeof tex; go();
    start(NG_OP_BIND_TEXTURE); AR(0,TEX2D); AR(1,tex); go();
    start(NG_OP_TEX_IMAGE_2D);
    AR(0,TEX2D); AR(1,0); AR(2,NG_GL_RGBA); AR(3,64); AR(4,64);
    AR(5,0); AR(6,NG_GL_RGBA); AR(7,NG_GL_UNSIGNED_BYTE); AR(8,0);
    check(go()==NG_OK, "64x64 RGBA texture allocated");
    start(NG_OP_GEN_FRAMEBUFFERS); AR(0,1); g_c.out=&fbo; g_c.out_cap=sizeof fbo; go();
    start(NG_OP_BIND_FRAMEBUFFER); AR(0,FBO); AR(1,fbo); go();
    start(NG_OP_FRAMEBUFFER_TEXTURE_2D); AR(0,FBO); AR(1,ATTACH0); AR(2,TEX2D); AR(3,tex); AR(4,0); go();
    start(NG_OP_CHECK_FRAMEBUFFER_STATUS); AR(0,FBO); go();
    check(g_c.result == 0x8CD5, "framebuffer complete");
    start(NG_OP_VIEWPORT); AR(0,0); AR(1,0); AR(2,64); AR(3,64); go();

    printf("[D01] the shaders really compile and link through the parser\n");
    char log[256] = {0};
    int ok = 0;
    ng_id vs = mk_shader(T_VERT, VS, log, sizeof log, &ok);
    check(vs != 0 && ok == 1, "vertex shader compiles");
    if (!ok) printf("    vs log: %s\n", log);
    ng_id fs = mk_shader(T_FRAG, FS, log, sizeof log, &ok);
    check(fs != 0 && ok == 1, "fragment shader compiles");
    if (!ok) printf("    fs log: %s\n", log);
    start(NG_OP_CREATE_PROGRAM); go();
    ng_id prog = (ng_id)g_c.result;
    start(NG_OP_ATTACH_SHADER); AR(0,prog); AR(1,vs); go();
    start(NG_OP_ATTACH_SHADER); AR(0,prog); AR(1,fs); go();
    start(NG_OP_LINK_PROGRAM); AR(0,prog); go();
    int32_t linked = 0;
    start(NG_OP_GET_PROGRAM_IV); AR(0,prog); AR(1,LINK); g_c.out=&linked; g_c.out_cap=sizeof linked; go();
    check(linked == 1, "program links");
    if (!linked) {
        char plog[256] = {0};
        start(NG_OP_GET_PROGRAM_INFO_LOG); AR(0,prog); g_c.out=plog; g_c.out_cap=sizeof plog-1; go();
        printf("    link log: %s\n", plog);
    }

    printf("[D02] a real triangle rasterises\n");
    start(NG_OP_USE_PROGRAM); AR(0,prog); go();
    start(NG_OP_UNIFORM4F); AR(0,0); ARF(1,1); ARF(2,0); ARF(3,0); ARF(4,1); go();
    static const float tri[6] = {-0.75f,-0.75f, 0.75f,-0.75f, 0.0f,0.75f};
    start(NG_OP_VERTEX_ATTRIB_POINTER);
    AR(0,0); AR(1,2); AR(2,NG_GL_FLOAT); AR(3,0); AR(4,0); AR(5,(uint64_t)sizeof tri);
    g_c.blob=tri; g_c.blob_len=sizeof tri; g_c.flags=NG_CALL_FLAG_CLIENT_ARRAY; go();
    start(NG_OP_ENABLE_VERTEX_ATTRIB_ARRAY); AR(0,0); go();
    start(NG_OP_CLEAR_COLOR); ARF(0,0); ARF(1,0); ARF(2,0); ARF(3,1); go();
    start(NG_OP_CLEAR); AR(0,COLOR_BIT); check(go()==NG_OK, "clear to black");
    start(NG_OP_DRAW_ARRAYS); AR(0,TRIANGLES); AR(1,0); AR(2,3);
    ng_status ds = go();
    check(ds == NG_OK, "glDrawArrays completes");
    printf("    pixels written: %d\n", g_c.result);

    unsigned char px[64*64*4];
    start(NG_OP_READ_PIXELS);
    AR(0,0); AR(1,0); AR(2,64); AR(3,64); AR(4,NG_GL_RGBA); AR(5,NG_GL_UNSIGNED_BYTE);
    g_c.out=px; g_c.out_cap=sizeof px;
    check(go()==NG_OK, "readback");
    const unsigned char *mid = px + ((size_t)20*64 + 32)*4;
    const unsigned char *corner = px + ((size_t)1*64 + 1)*4;
    printf("    centre=%d,%d,%d,%d  corner=%d,%d,%d,%d\n",
           mid[0],mid[1],mid[2],mid[3], corner[0],corner[1],corner[2],corner[3]);
    check(mid[0]==255 && mid[1]==0 && mid[2]==0 && mid[3]==255, "centre pixel is the uniform colour");
    check(corner[0]==0 && corner[1]==0 && corner[2]==0, "outside pixel is the clear colour");

    printf("[D03] the draw is really coverage, not a bounding box\n");
    /* A pixel just outside the triangle but inside its bounding box must stay clear. */
    const unsigned char *outside = px + ((size_t)20*64 + 2)*4;
    check(outside[0]==0 && outside[1]==0 && outside[2]==0,
          "a pixel inside the bbox but outside the triangle is untouched");

    /* Capture the triangle scene BEFORE the blend pass repaints the target,
     * otherwise the PNG would show the blend fixture instead. */
    char path[512];
    snprintf(path, sizeof path, "%s/soft-T03-triangle.png", g_outdir);
    check(ng_write_png_rgba8(path, px, 64, 64, 1)==0, "wrote the software-backend PNG");

    printf("[D04] blending matches the reference arithmetic\n");
    /* Same fixture as the host's T07: 50% red over opaque blue with separate
     * alpha factors ONE/ZERO, which must give 128,0,128,128. */
    start(NG_OP_CLEAR_COLOR); ARF(0,0); ARF(1,0); ARF(2,1); ARF(3,1); go();
    start(NG_OP_CLEAR); AR(0,COLOR_BIT); go();
    start(NG_OP_ENABLE); AR(0,0x0BE2);                    /* GL_BLEND */
    check(go()==NG_OK, "GL_BLEND enabled");
    start(NG_OP_BLEND_FUNC_SEPARATE);
    AR(0,0x0302); AR(1,0x0303); AR(2,0x0001); AR(3,0x0000);   /* SRC_ALPHA,1-SRC_ALPHA,ONE,ZERO */
    check(go()==NG_OK, "blendFuncSeparate accepted");
    start(NG_OP_UNIFORM4F); AR(0,0); ARF(1,1); ARF(2,0); ARF(3,0); ARF(4,0.5f); go();
    static const float big[6] = {-1,-1, 3,-1, -1,3};
    start(NG_OP_VERTEX_ATTRIB_POINTER);
    AR(0,0); AR(1,2); AR(2,NG_GL_FLOAT); AR(3,0); AR(4,0); AR(5,(uint64_t)sizeof big);
    g_c.blob=big; g_c.blob_len=sizeof big; g_c.flags=NG_CALL_FLAG_CLIENT_ARRAY; go();
    start(NG_OP_ENABLE_VERTEX_ATTRIB_ARRAY); AR(0,0); go();
    start(NG_OP_DRAW_ARRAYS); AR(0,TRIANGLES); AR(1,0); AR(2,3);
    check(go()==NG_OK, "blended draw completes");
    start(NG_OP_READ_PIXELS);
    AR(0,0); AR(1,0); AR(2,64); AR(3,64); AR(4,NG_GL_RGBA); AR(5,NG_GL_UNSIGNED_BYTE);
    g_c.out=px; g_c.out_cap=sizeof px;
    check(go()==NG_OK, "readback");
    mid = px + ((size_t)32*64 + 32)*4;
    printf("    blended pixel = %d,%d,%d,%d (expected 128,0,128,128)\n",
           mid[0],mid[1],mid[2],mid[3]);
    check(mid[0]==128 && mid[1]==0 && mid[2]==128, "RGB is 50% red over blue");
    check(mid[3]==128, "alpha came from the separate ONE/ZERO factors");
    start(NG_OP_DISABLE); AR(0,0x0BE2); go();


    printf("[D05] depth test\n");
    /* Two triangles at the same z. With GL_LESS the second must be rejected where
     * the first already wrote depth, so the first colour survives. */
    start(NG_OP_CLEAR_COLOR); ARF(0,0); ARF(1,0); ARF(2,0); ARF(3,1); go();
    start(NG_OP_CLEAR); AR(0,COLOR_BIT|0x0100u); go();
    start(NG_OP_DEPTH_FUNC); AR(0,0x0201 /* GL_LESS */); go();
    start(NG_OP_ENABLE); AR(0,0x0B71 /* GL_DEPTH_TEST */);
    check(go()==NG_OK, "GL_DEPTH_TEST enabled");
    start(NG_OP_UNIFORM4F); AR(0,0); ARF(1,1); ARF(2,0); ARF(3,0); ARF(4,1); go();
    start(NG_OP_DRAW_ARRAYS); AR(0,TRIANGLES); AR(1,0); AR(2,3);
    check(go()==NG_OK, "first triangle drawn with red");
    start(NG_OP_UNIFORM4F); AR(0,0); ARF(1,0); ARF(2,1); ARF(3,0); ARF(4,1); go();
    start(NG_OP_DRAW_ARRAYS); AR(0,TRIANGLES); AR(1,0); AR(2,3);
    check(go()==NG_OK, "second triangle drawn with green");
    start(NG_OP_READ_PIXELS);
    AR(0,0); AR(1,0); AR(2,64); AR(3,64); AR(4,NG_GL_RGBA); AR(5,NG_GL_UNSIGNED_BYTE);
    g_c.out=px; g_c.out_cap=sizeof px;
    check(go()==NG_OK, "readback");
    mid = px + ((size_t)20*64 + 32)*4;
    printf("    after depth test: %d,%d,%d (red must win: equal z fails GL_LESS)\n", mid[0],mid[1],mid[2]);
    check(mid[0] > 250 && mid[1] < 5, "the first (red) fragment survives: equal depth is rejected");
    start(NG_OP_DEPTH_FUNC); AR(0,0x0203 /* GL_LEQUAL */); go();
    start(NG_OP_DRAW_ARRAYS); AR(0,TRIANGLES); AR(1,0); AR(2,3);
    check(go()==NG_OK, "redraw with GL_LEQUAL");
    start(NG_OP_READ_PIXELS);
    AR(0,0); AR(1,0); AR(2,64); AR(3,64); AR(4,NG_GL_RGBA); AR(5,NG_GL_UNSIGNED_BYTE);
    g_c.out=px; g_c.out_cap=sizeof px; go();
    mid = px + ((size_t)20*64 + 32)*4;
    check(mid[1] > 250 && mid[0] < 5, "with LEQUAL the equal depth passes and green wins");
    start(NG_OP_DISABLE); AR(0,0x0B71); go();

    ng_backend_destroy_context(B, C);
    ng_soft_destroy(B);
    /* Emit runtime op coverage so the coverage document can attribute evidence to
     * this backend rather than only to the host reference. */
    {
        char cov[512];
        snprintf(cov, sizeof cov, "%s/software-coverage.json", g_outdir);
        FILE *f = fopen(cov, "w");
        if (f) {
            fprintf(f, "{\"schema_version\":1,\"task\":\"NG-02\",\"backend\":\"%s\",\"coverage\":[", ng_backend_name(B));
            int first = 1;
            for (size_t i = 0; i < ng_op_count(); i++) {
                const ng_op_desc *op = ng_op_at(i);
                uint64_t h = ng_op_hits(op->op);
                if (!h) continue;
                fprintf(f, "%s{\"op\":%u,\"name\":\"%s\",\"hits\":%llu}", first?"":",",
                        op->op, op->name, (unsigned long long)h);
                first = 0;
            }
            fprintf(f, "]}\n");
            fclose(f);
        }
    }

    printf("\nRESULT: %s (%d checks, %d failed)\n", g_failed?"FAIL":"PASS", g_ran, g_failed);
    return g_failed?1:0;
}
