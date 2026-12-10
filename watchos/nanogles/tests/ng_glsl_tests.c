/* ng_glsl_tests.c — tests the GLSL ES 1.00 subset front end.
 *
 * These check that the fixtures really parse, that malformed sources get a real
 * position-bearing error, that undeclared identifiers are caught, and that an
 * unsupported program shape is refused rather than mis-classified.
 */
#include <stdio.h>
#include <string.h>

#include "ng_glsl.h"

static int g_ran, g_failed;
static void check(int cond, const char *what) {
    printf("  %-62s %s\n", what, cond ? "OK" : "FAIL");
    g_ran++;
    if (!cond) g_failed++;
}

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

int main(void) {
    char log[NG_GLSL_MAX_ERROR];
    ng_glsl_program prog;
    printf("== NanoGLES GLSL subset front end ==\n\n");

    printf("[G01] the fixtures really parse and classify\n");
    check(ng_glsl_check(VS_SOLID, strlen(VS_SOLID), log, sizeof log) == NG_OK, "vertex solid compiles");
    check(ng_glsl_check(FS_SOLID, strlen(FS_SOLID), log, sizeof log) == NG_OK, "fragment solid compiles");
    ng_status s = ng_glsl_analyse(VS_SOLID, strlen(VS_SOLID), FS_SOLID, strlen(FS_SOLID),
                                  &prog, log, sizeof log);
    check(s == NG_OK, "the solid pair analyses");
    check(prog.shape == NG_SHAPE_SOLID_COLOR, "classified as solid uniform colour");
    check(prog.has_position_attr && prog.has_color_uniform, "interface reports a_position and u_color");
    printf("    log='%s'\n", log);

    s = ng_glsl_analyse(VS_UV, strlen(VS_UV), FS_TEX, strlen(FS_TEX), &prog, log, sizeof log);
    check(s == NG_OK, "the textured pair analyses");
    check(prog.shape == NG_SHAPE_TEX_TIMES_TINT, "classified as texture*tint");
    check(prog.has_sampler_uniform && prog.has_tint_uniform && prog.has_varying_uv,
          "interface reports u_tex, u_tint and v_uv");
    printf("    %d interface declarations recovered\n", prog.ndecl);

    printf("[G02] malformed sources get a real, positioned error\n");
    const char *bad_syntax = "void main( {\n";
    check(ng_glsl_check(bad_syntax, strlen(bad_syntax), log, sizeof log) == NG_BAD_ARGUMENT,
          "syntax error is rejected");
    printf("    log='%s'\n", log);
    check(strstr(log, "ERROR: 0:") != NULL, "the message carries a location");

    const char *bad_ident = "void main() { gl_Position = nope; }\n";
    check(ng_glsl_check(bad_ident, strlen(bad_ident), log, sizeof log) == NG_BAD_ARGUMENT,
          "an undeclared identifier is rejected");
    check(strstr(log, "undeclared") != NULL, "and the message says so");

    const char *no_main = "uniform vec4 u;\n";
    check(ng_glsl_check(no_main, strlen(no_main), log, sizeof log) == NG_BAD_ARGUMENT,
          "a shader without main() is rejected");
    check(strstr(log, "main") != NULL, "and the message names main");

    const char *unbalanced = "void main() { gl_Position = vec4(1.0); \n";
    check(ng_glsl_check(unbalanced, strlen(unbalanced), log, sizeof log) == NG_BAD_ARGUMENT,
          "an unbalanced brace is rejected");

    const char *bad_comment = "void main() { /* unterminated \n";
    check(ng_glsl_check(bad_comment, strlen(bad_comment), log, sizeof log) == NG_BAD_ARGUMENT,
          "an unterminated comment is rejected");
    printf("    log='%s'\n", log);

    printf("[G03] an unsupported shape is refused, not mis-classified\n");
    const char *fs_other =
        "precision mediump float;\n"
        "uniform vec4 u_color;\n"
        "void main() { gl_FragColor = vec4(1.0, 0.0, 0.0, 1.0) * u_color; }\n";
    s = ng_glsl_analyse(VS_SOLID, strlen(VS_SOLID), fs_other, strlen(fs_other),
                        &prog, log, sizeof log);
    check(s == NG_UNSUPPORTED, "a shape outside the implemented set returns NG_UNSUPPORTED");
    check(prog.shape == NG_SHAPE_UNKNOWN, "and is not given a shape it does not have");
    printf("    log='%s'\n", log);

    const char *vs_no_attr = "void main() { gl_Position = vec4(0.0,0.0,0.0,1.0); }\n";
    s = ng_glsl_analyse(vs_no_attr, strlen(vs_no_attr), FS_SOLID, strlen(FS_SOLID),
                        &prog, log, sizeof log);
    check(s == NG_UNSUPPORTED, "a vertex shader without a_position is refused");
    check(strstr(log, "a_position") != NULL, "and says which attribute is missing");

    printf("[G04] comments and precision statements are handled\n");
    const char *with_comments =
        "// leading comment\n"
        "/* block\n   comment */\n"
        "precision mediump float;\n"
        "uniform vec4 u_color;\n"
        "void main() {\n"
        "  gl_FragColor = u_color; // trailing\n"
        "}\n";
    check(ng_glsl_check(with_comments, strlen(with_comments), log, sizeof log) == NG_OK,
          "comments and a precision statement parse");

    printf("\nRESULT: %s (%d checks, %d failed)\n", g_failed ? "FAIL" : "PASS", g_ran, g_failed);
    return g_failed ? 1 : 0;
}
