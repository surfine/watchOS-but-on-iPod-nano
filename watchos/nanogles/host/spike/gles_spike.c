/* NG-02a feasibility spike: does this host provide a REAL GLES2 implementation
 * (real GLSL ES 1.00 compile/link, real rasterisation, real readback)?
 * Prints measured strings; no values are synthesised. Exit code 0 only if every
 * required capability was actually observed. */
#include <stdio.h>
#include <string.h>
#include <OpenGLES/ES2/gl.h>
#include <OpenGLES/ES2/glext.h>
#include <OpenGLES/EAGL.h>

static int fails;
static void chk(int cond, const char *what) {
    printf("%-46s %s\n", what, cond ? "OK" : "FAIL");
    if (!cond) fails++;
}
static const char *gs(GLenum e) { const GLubyte *s = glGetString(e); return s ? (const char *)s : "(null)"; }

int main(void) {
    printf("== EAGL/GLES2 spike ==\n");
    EAGLContext *ctx = [[EAGLContext alloc] initWithAPI:kEAGLRenderingAPIOpenGLES2];
    chk(ctx != nil, "EAGLContext initWithAPI:kEAGLRenderingAPIOpenGLES2");
    if (!ctx) { printf("RESULT: BLOCKED\n"); return 2; }
    chk([EAGLContext setCurrentContext:ctx], "+setCurrentContext:");
    chk([EAGLContext currentContext] == ctx, "+currentContext identity");
    chk([ctx API] == kEAGLRenderingAPIOpenGLES2, "-API == GLES2");

    printf("GL_VENDOR   = %s\n", gs(GL_VENDOR));
    printf("GL_RENDERER = %s\n", gs(GL_RENDERER));
    printf("GL_VERSION  = %s\n", gs(GL_VERSION));
    printf("GL_SHADING_LANGUAGE_VERSION = %s\n", gs(GL_SHADING_LANGUAGE_VERSION));
    GLint n = 0; glGetIntegerv(GL_MAX_TEXTURE_SIZE, &n); printf("GL_MAX_TEXTURE_SIZE = %d\n", n);

    /* Offscreen colour texture + FBO: no window, no drawable. */
    GLuint tex = 0, fbo = 0;
    glGenTextures(1, &tex); glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 16, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glGenFramebuffers(1, &fbo); glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    GLenum st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    printf("glCheckFramebufferStatus = 0x%04x\n", st);
    chk(st == GL_FRAMEBUFFER_COMPLETE, "offscreen FBO complete");

    /* Real shader compiler round trip. */
    const char *vs_src =
        "attribute vec2 a_position;\n"
        "void main() { gl_Position = vec4(a_position, 0.0, 1.0); }\n";
    const char *fs_src =
        "precision mediump float;\n"
        "uniform vec4 u_color;\n"
        "void main() { gl_FragColor = u_color; }\n";
    GLuint vs = glCreateShader(GL_VERTEX_SHADER);
    glShaderSource(vs, 1, &vs_src, NULL); glCompileShader(vs);
    GLint ok = 0; glGetShaderiv(vs, GL_COMPILE_STATUS, &ok);
    chk(vs != 0 && ok == GL_TRUE, "vertex shader compiled by real compiler");
    if (!ok) { char log[512]; glGetShaderInfoLog(vs, sizeof log, NULL, log); printf("VS LOG: %s\n", log); }

    GLuint fs = glCreateShader(GL_FRAGMENT_SHADER);
    glShaderSource(fs, 1, &fs_src, NULL); glCompileShader(fs);
    glGetShaderiv(fs, GL_COMPILE_STATUS, &ok);
    chk(fs != 0 && ok == GL_TRUE, "fragment shader compiled by real compiler");

    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs); glAttachShader(prog, fs);
    glBindAttribLocation(prog, 0, "a_position");
    glLinkProgram(prog);
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    chk(prog != 0 && ok == GL_TRUE, "program linked");
    if (!ok) { char log[512]; glGetProgramInfoLog(prog, sizeof log, NULL, log); printf("LINK LOG: %s\n", log); }

    /* Invalid shader must genuinely fail. */
    const char *bad = "void main( {\n";
    GLuint bs = glCreateShader(GL_VERTEX_SHADER);
    glShaderSource(bs, 1, &bad, NULL); glCompileShader(bs);
    GLint bok = 1; glGetShaderiv(bs, GL_COMPILE_STATUS, &bok);
    chk(bok == GL_FALSE, "invalid GLSL rejected by compiler");

    /* Draw + readback. */
    glUseProgram(prog);
    glViewport(0, 0, 16, 16);
    glClearColor(0.0f, 0.0f, 1.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    static const GLfloat tri[] = { -0.75f,-0.75f, 0.75f,-0.75f, 0.0f,0.75f };
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, tri);
    glUniform4f(glGetUniformLocation(prog, "u_color"), 1.0f, 0.0f, 0.0f, 1.0f);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glFinish();

    unsigned char px[16 * 16 * 4];
    glReadPixels(0, 0, 16, 16, GL_RGBA, GL_UNSIGNED_BYTE, px);
    GLenum err = glGetError();
    chk(err == GL_NO_ERROR, "glGetError after draw/readback == 0");
    /* centre of the triangle (pixel 8,8), corner outside it (0,0) */
    const unsigned char *c = &px[(8 * 16 + 8) * 4];
    const unsigned char *d = &px[0];
    printf("centre  rgba = %3d %3d %3d %3d\n", c[0], c[1], c[2], c[3]);
    printf("corner  rgba = %3d %3d %3d %3d\n", d[0], d[1], d[2], d[3]);
    chk(c[0] > 200 && c[1] < 60 && c[2] < 60, "centre pixel is the triangle colour");
    chk(d[0] < 60 && d[1] < 60 && d[2] > 200, "corner pixel is the clear colour");

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteFramebuffers(1, &fbo); glDeleteTextures(1, &tex);
    glDeleteShader(vs); glDeleteShader(fs); glDeleteShader(bs); glDeleteProgram(prog);
    [EAGLContext setCurrentContext:nil];

    printf("RESULT: %s (%d failures)\n", fails ? "FAIL" : "PASS", fails);
    return fails ? 1 : 0;
}
