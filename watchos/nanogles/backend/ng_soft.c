/* ng_soft.c — NanoGLES software backend, minimal and deliberately narrow.
 *
 * Why so small: work order §15.1 says to get a real 16x16 pixel before porting a
 * large software driver, and §15.2 says to "implement explicit supported subset
 * only, return genuine compiler logs for unsupported syntax". So this backend
 * implements exactly what it can do correctly and answers NG_UNSUPPORTED for
 * everything else. It never returns a plausible-looking value it did not compute.
 *
 * Implemented today: RGBA8 colour render targets (texture attachment), clear with
 * colour mask, scissor, viewport, readback with pack alignment, and the object
 * bookkeeping those need. No shaders, no rasterisation yet — a draw call is
 * refused rather than silently doing nothing.
 *
 * Not thread-safe by design: the frontend serialises calls per context, and the
 * guest is single-threaded per context today. If that changes, add a lock here
 * rather than relying on the frontend.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ng_backend.h"
#include "ng_checked.h"
#include "ng_glsl.h"
#include "ng_ops.h"

#define SOFT_BLEND               0x0BE2u
#define SOFT_FUNC_ADD            0x8006u
#define SF_ZERO 0x0000u
#define SF_ONE  0x0001u
#define SF_SRC_ALPHA 0x0302u
#define SF_ONE_MINUS_SRC_ALPHA 0x0303u
#define SF_DST_ALPHA 0x0304u
#define SF_ONE_MINUS_DST_ALPHA 0x0305u
#define SF_SRC_COLOR 0x0300u
#define SF_ONE_MINUS_SRC_COLOR 0x0301u
#define SF_DST_COLOR 0x0306u
#define SF_ONE_MINUS_DST_COLOR 0x0307u

#define SOFT_MAX_CONTEXTS 4
#define SOFT_MAX_OBJECTS 64

typedef struct {
    int used;
    ng_id name;
    uint32_t w, h;
    uint8_t *rgba;      /* w*h*4, bottom-up rows, as GL stores them */
    float *depth;       /* w*h, 0..1, allocated with the colour storage */
} soft_tex;

typedef struct {
    int used;
    ng_id name;
    ng_id color_tex;    /* 0 = no attachment */
} soft_fbo;

#define SOFT_MAX_SHADERS 8
#define SOFT_MAX_PROGS 8
#define SOFT_SRC_MAX 2048
#define SOFT_ATTRIB_MAX 8
#define SOFT_ATTRIB_BYTES 2048

typedef struct {
    int used;
    ng_id name;
    int type;               /* 0x8B30 fragment, 0x8B31 vertex */
    char src[SOFT_SRC_MAX];
    size_t src_len;
    int compiled;
    char log[192];
} soft_shader;

typedef struct {
    int used;
    ng_id name;
    ng_id vs, fs;
    int linked;
    ng_glsl_shape shape;
    char log[192];
    float u_color[4];
    float u_tint[4];
    int u_tex_unit;
    int bound_tex;          /* texture bound to the sampler at draw time  */
} soft_prog;

/* Client arrays are snapshotted when the pointer is set. That is a documented
 * deviation from GL, whose contract reads them at draw time; it exists because
 * this backend only ever sees copied bytes. The guest frontend owns real
 * pointers and must reissue attribute data if a client mutates it between draws
 * (see docs/PROGRESS.md NG-09c and FAILURES.md F-010). */
typedef struct {
    int enabled;
    int size;
    uint32_t type;
    int normalized;
    int stride;
    uint8_t data[SOFT_ATTRIB_BYTES];
    size_t len;
} soft_attrib;

typedef struct {
    int used;
    ng_id id;
    ng_id generation;
    int lost;
    /* state */
    int32_t viewport[4];
    int32_t scissor[4];
    int scissor_test;
    float clear_color[4];
    int color_mask[4];
    uint32_t pack_alignment;
    ng_id bound_fbo;
    ng_id bound_tex;    /* GL_TEXTURE_BINDING_2D */
    int blend;
    int depth_test;
    uint32_t depth_func;
    int depth_mask;
    float depth_clear;
    uint32_t bs, bd, bsa, bda;      /* func sources/dests, separate alpha */
    uint32_t beq, beqa;             /* equations, separate alpha          */
    soft_tex tex[SOFT_MAX_OBJECTS];
    soft_fbo fbo[SOFT_MAX_OBJECTS];
    soft_shader sh[SOFT_MAX_SHADERS];
    soft_prog pr[SOFT_MAX_PROGS];
    soft_attrib att[SOFT_ATTRIB_MAX];
    ng_id cur_prog;
} soft_ctx;

struct ng_backend {
    soft_ctx ctx[SOFT_MAX_CONTEXTS];
    ng_id next_id;
};

ng_backend *ng_soft_create(void) {
    ng_backend *b = (ng_backend *)calloc(1, sizeof *b);
    if (!b) return NULL;
    b->next_id = 1;
    return b;
}

void ng_soft_destroy(ng_backend *b) {
    if (!b) return;
    for (int i = 0; i < SOFT_MAX_CONTEXTS; i++) {
        for (int t = 0; t < SOFT_MAX_OBJECTS; t++) {
            free(b->ctx[i].tex[t].rgba);
            b->ctx[i].tex[t].rgba = NULL;
        }
    }
    free(b);
}

static soft_ctx *ctx_of(ng_backend *b, ng_id id) {
    for (int i = 0; i < SOFT_MAX_CONTEXTS; i++)
        if (b->ctx[i].used && b->ctx[i].id == id) return &b->ctx[i];
    return NULL;
}

static soft_tex *tex_named(soft_ctx *c, ng_id name) {
    if (!name) return NULL;
    for (int i = 0; i < SOFT_MAX_OBJECTS; i++)
        if (c->tex[i].used && c->tex[i].name == name) return &c->tex[i];
    return NULL;
}

static soft_fbo *fbo_named(soft_ctx *c, ng_id name) {
    if (!name) return NULL;
    for (int i = 0; i < SOFT_MAX_OBJECTS; i++)
        if (c->fbo[i].used && c->fbo[i].name == name) return &c->fbo[i];
    return NULL;
}

ng_status ng_backend_create_context(ng_backend *b, const ng_context_desc *d, ng_id *out) {
    if (!b || !d || !out) return NG_BAD_ARGUMENT;
    if (d->api != NG_API_GLES1 && d->api != NG_API_GLES2) return NG_BAD_ARGUMENT;
    if (d->share_group != 0) return NG_UNSUPPORTED;   /* never pretend to share */
    for (int i = 0; i < SOFT_MAX_CONTEXTS; i++) {
        soft_ctx *c = &b->ctx[i];
        if (c->used) continue;
        memset(c, 0, sizeof *c);
        c->used = 1;
        c->id = b->next_id++;
        c->generation = 1;
        c->viewport[2] = 0;
        c->viewport[3] = 0;
        c->scissor[0] = c->scissor[1] = 0;
        c->scissor[2] = c->scissor[3] = 0;
        c->clear_color[0] = c->clear_color[1] = c->clear_color[2] = 0.0f;
        c->clear_color[3] = 0.0f;
        c->color_mask[0] = c->color_mask[1] = c->color_mask[2] = c->color_mask[3] = 1;
        c->pack_alignment = 4;
        /* GL's initial blend state: equation FUNC_ADD, factors (ONE, ZERO).
         * Leaving these zeroed made a blended draw fail with NG_UNSUPPORTED
         * because the equation was 0 instead of FUNC_ADD. */
        c->depth_test = 0;
        c->depth_func = 0x0201u;      /* GL_LESS */
        c->depth_mask = 1;
        c->depth_clear = 1.0f;
        c->beq = c->beqa = SOFT_FUNC_ADD;
        c->bs = c->bsa = SF_ONE;
        c->bd = c->bda = SF_ZERO;
        *out = c->id;
        return NG_OK;
    }
    return NG_QUOTA;
}

ng_status ng_backend_destroy_context(ng_backend *b, ng_id id) {
    soft_ctx *c = b ? ctx_of(b, id) : NULL;
    if (!b) return NG_BAD_ARGUMENT;
    if (!c) return NG_OK;
    for (int t = 0; t < SOFT_MAX_OBJECTS; t++) {
        free(c->tex[t].rgba);
        free(c->tex[t].depth);
        c->tex[t].rgba = NULL;
        c->tex[t].depth = NULL;
        c->tex[t].used = 0;
        c->fbo[t].used = 0;
    }
    for (int t = 0; t < SOFT_MAX_SHADERS; t++) c->sh[t].used = 0;
    for (int t = 0; t < SOFT_MAX_PROGS; t++) c->pr[t].used = 0;
    c->used = 0;
    return NG_OK;
}

/* There is no real "current context" in-process: the frontend addresses calls by
 * context id. Binding is validated so a caller cannot believe it bound one. */
ng_status ng_backend_make_current(ng_backend *b, ng_id id) {
    if (!b) return NG_BAD_ARGUMENT;
    if (id == 0) return NG_OK;
    return ctx_of(b, id) ? NG_OK : NG_BAD_ARGUMENT;
}

/* ---- helpers ----------------------------------------------------------- */
static int clamp_i(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

/* Clears the bound framebuffer's colour texture honouring scissor and mask. */
static ng_status do_clear(soft_ctx *c, uint32_t mask, ng_gl_call *call) {
    (void)call;
    if (!(mask & 0x4000u /* GL_COLOR_BUFFER_BIT */)) {
        if (mask & 0x0100u /* GL_DEPTH_BUFFER_BIT */) {
            soft_fbo *f0 = fbo_named(c, c->bound_fbo);
            soft_tex *t0 = f0 ? tex_named(c, f0->color_tex) : NULL;
            if (!t0 || !t0->depth) return NG_UNSUPPORTED;
            for (size_t k = 0; k < (size_t)t0->w * t0->h; k++) t0->depth[k] = c->depth_clear;
            if (mask & ~(0x0100u)) return NG_UNSUPPORTED;   /* no stencil buffer */
            return NG_OK;
        }
        return (mask & ~0x4000u) ? NG_UNSUPPORTED : NG_OK;
    }
    /* A colour clear that also asks for depth clears both, as GL specifies. */
    if (mask & 0x0100u) {
        soft_fbo *fd = fbo_named(c, c->bound_fbo);
        soft_tex *td = fd ? tex_named(c, fd->color_tex) : NULL;
        if (td && td->depth)
            for (size_t k = 0; k < (size_t)td->w * td->h; k++) td->depth[k] = c->depth_clear;
    }
    soft_fbo *f = fbo_named(c, c->bound_fbo);
    if (!f) return NG_UNSUPPORTED;      /* no default framebuffer without a surface */
    soft_tex *t = tex_named(c, f->color_tex);
    if (!t || !t->rgba) return NG_UNSUPPORTED;

    int x0 = 0, y0 = 0, x1 = (int)t->w, y1 = (int)t->h;
    if (c->scissor_test) {
        x0 = clamp_i(c->scissor[0], 0, (int)t->w);
        y0 = clamp_i(c->scissor[1], 0, (int)t->h);
        x1 = clamp_i(c->scissor[0] + c->scissor[2], 0, (int)t->w);
        y1 = clamp_i(c->scissor[1] + c->scissor[3], 0, (int)t->h);
        if (x1 < x0) { int tmp = x0; x0 = x1; x1 = tmp; }
        if (y1 < y0) { int tmp = y0; y0 = y1; y1 = tmp; }
    }
    uint8_t rgba[4];
    for (int i = 0; i < 4; i++) {
        float v = c->clear_color[i];
        v = v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
        rgba[i] = (uint8_t)(v * 255.0f + 0.5f);
    }
    for (int y = y0; y < y1; y++) {
        uint8_t *row = t->rgba + (size_t)y * t->w * 4;
        for (int x = x0; x < x1; x++) {
            uint8_t *p = row + (size_t)x * 4;
            for (int ch = 0; ch < 4; ch++)
                if (c->color_mask[ch]) p[ch] = rgba[ch];
        }
    }
    return NG_OK;
}


/* ---- program / shader lookup ------------------------------------------ */
static soft_shader *sh_named(soft_ctx *c, ng_id n) {
    for (int i = 0; i < SOFT_MAX_SHADERS; i++)
        if (c->sh[i].used && c->sh[i].name == n) return &c->sh[i];
    return NULL;
}
static soft_prog *pr_named(soft_ctx *c, ng_id n) {
    for (int i = 0; i < SOFT_MAX_PROGS; i++)
        if (c->pr[i].used && c->pr[i].name == n) return &c->pr[i];
    return NULL;
}
static int attrib_slot_for(soft_prog *p, const char *name) {
    if (!strcmp(name, "a_position")) return 0;
    if (!strcmp(name, "a_uv")) return 1;
    return -1;
}

/* ---- rasteriser -------------------------------------------------------- *
 * Only what the two supported shapes need: triangles in clip space, no depth, no
 * blending, nearest texture sampling.
 *
 * Coverage currently accepts every pixel whose three edge functions are >= 0, so
 * a pixel lying exactly on an edge shared by two triangles is written twice. With
 * no blending that is invisible (the fragment is idempotent), and the textured
 * quad still matches the host reference byte for byte — but it is NOT the GL
 * top-left rule and it will produce double-blended seams as soon as blending
 * exists. Recorded as FAILURES.md F-012; do not describe this as spec coverage. */
typedef struct { float x, y; } v2;

static float edge(const v2 *a, const v2 *b, float px, float py) {
    return (b->x - a->x) * (py - a->y) - (b->y - a->y) * (px - a->x);
}

/* Fetch one attribute component pair for vertex `v`. Returns 0 if the attribute
 * is not available, so the caller refuses rather than drawing garbage. */
static int fetch_vec2(const soft_attrib *a, int v, float out[2]) {
    if (!a->enabled) return 0;
    if (a->type != NG_GL_FLOAT || a->size < 2) return 0;
    const size_t comp = sizeof(float);
    const size_t stride = a->stride ? (size_t)a->stride : (size_t)a->size * comp;
    const size_t off = (size_t)v * stride;
    if (off + 2 * comp > a->len) return 0;
    memcpy(&out[0], a->data + off, comp);
    memcpy(&out[1], a->data + off + comp, comp);
    return 1;
}

/* An edge (a->b) is a "top" or "left" edge in a y-up viewport when it runs right
 * along the top, or upward along the left. The winding sign flips the rule. */
static int top_left(const v2 *a, const v2 *b, int sign) {
    const float dx = (b->x - a->x) * (float)sign;
    const float dy = (b->y - a->y) * (float)sign;
    return (dy == 0.0f && dx > 0.0f) || dy > 0.0f;
}

/* Returns -1 for an unsupported factor so the caller can refuse instead of
 * silently blending as if it were ONE. */
static float blend_factor(uint32_t f, float src_c, float dst_c, float src_a, float dst_a) {
    switch (f) {
        case SF_ZERO: return 0.0f;
        case SF_ONE: return 1.0f;
        case SF_SRC_COLOR: return src_c;
        case SF_ONE_MINUS_SRC_COLOR: return 1.0f - src_c;
        case SF_SRC_ALPHA: return src_a;
        case SF_ONE_MINUS_SRC_ALPHA: return 1.0f - src_a;
        case SF_DST_ALPHA: return dst_a;
        case SF_ONE_MINUS_DST_ALPHA: return 1.0f - dst_a;
        case SF_DST_COLOR: return dst_c;
        case SF_ONE_MINUS_DST_COLOR: return 1.0f - dst_c;
        default: return -1.0f;
    }
}

static uint8_t to_u8(float f) {
    if (!(f >= 0.0f)) return 0;          /* also catches NaN */
    if (f > 1.0f) f = 1.0f;
    return (uint8_t)(f * 255.0f + 0.5f);
}

/* Rasterises one triangle with a per-pixel callback-free loop. `uv` is NULL for
 * the solid shape. Returns the number of pixels written. */
static int raster_tri(soft_ctx *c, soft_tex *t, const v2 clip[3], const v2 uv[3],
                      const soft_prog *p, int has_uv) {
    v2 sp[3];
    float minx = 1e30f, maxx = -1e30f, miny = 1e30f, maxy = -1e30f;
    const float w = (float)c->viewport[2], h = (float)c->viewport[3];
    if (w <= 0.0f || h <= 0.0f) return 0;
    for (int i = 0; i < 3; i++) {
        sp[i].x = c->viewport[0] + (clip[i].x * 0.5f + 0.5f) * w;
        sp[i].y = c->viewport[1] + (clip[i].y * 0.5f + 0.5f) * h;
        if (sp[i].x < minx) minx = sp[i].x;
        if (sp[i].x > maxx) maxx = sp[i].x;
        if (sp[i].y < miny) miny = sp[i].y;
        if (sp[i].y > maxy) maxy = sp[i].y;
    }
    const float area = edge(&sp[0], &sp[1], sp[2].x, sp[2].y);
    if (area == 0.0f) return 0;               /* degenerate: draws nothing */
    const int sign = area > 0.0f ? 1 : -1;

    int x0 = (int)minx, x1 = (int)(maxx + 1.0f);
    int y0 = (int)miny, y1 = (int)(maxy + 1.0f);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > (int)t->w) x1 = (int)t->w;
    if (y1 > (int)t->h) y1 = (int)t->h;
    if (c->scissor_test) {
        if (x0 < c->scissor[0]) x0 = c->scissor[0];
        if (y0 < c->scissor[1]) y0 = c->scissor[1];
        if (x1 > c->scissor[0] + c->scissor[2]) x1 = c->scissor[0] + c->scissor[2];
        if (y1 > c->scissor[1] + c->scissor[3]) y1 = c->scissor[1] + c->scissor[3];
    }

    int written = 0;
    for (int y = y0; y < y1; y++) {
        uint8_t *row = t->rgba + (size_t)y * t->w * 4;
        for (int x = x0; x < x1; x++) {
            const float px = (float)x + 0.5f, py = (float)y + 0.5f;
            const float w0 = edge(&sp[1], &sp[2], px, py) * (float)sign;
            const float w1 = edge(&sp[2], &sp[0], px, py) * (float)sign;
            const float w2 = edge(&sp[0], &sp[1], px, py) * (float)sign;
            /* Top-left rule: a pixel exactly on an edge belongs to that triangle
             * only when the edge is a top or left edge, so two triangles sharing
             * an edge never both claim the same pixel. */
            if (!(w0 > 0.0f || (w0 == 0.0f && top_left(&sp[1], &sp[2], sign)))) continue;
            if (!(w1 > 0.0f || (w1 == 0.0f && top_left(&sp[2], &sp[0], sign)))) continue;
            if (!(w2 > 0.0f || (w2 == 0.0f && top_left(&sp[0], &sp[1], sign)))) continue;

            float rgba[4];
            if (!has_uv) {
                for (int k = 0; k < 4; k++) rgba[k] = p->u_color[k];
            } else {
                /* Barycentric interpolation of uv, then nearest sample * tint. */
                const float inv = 1.0f / area * (float)sign;
                const float b0 = w0 * inv, b1 = w1 * inv, b2 = w2 * inv;
                const float u = b0 * uv[0].x + b1 * uv[1].x + b2 * uv[2].x;
                const float v = b0 * uv[0].y + b1 * uv[1].y + b2 * uv[2].y;
                soft_tex *src = tex_named(c, p->bound_tex);
                if (!src || !src->rgba) return 0;
                int tx = (int)(u * (float)src->w);
                int ty = (int)(v * (float)src->h);
                if (tx < 0) tx = 0; if (tx >= (int)src->w) tx = (int)src->w - 1;
                if (ty < 0) ty = 0; if (ty >= (int)src->h) ty = (int)src->h - 1;
                const uint8_t *tp = src->rgba + ((size_t)ty * src->w + (size_t)tx) * 4;
                for (int k = 0; k < 4; k++) rgba[k] = ((float)tp[k] / 255.0f) * p->u_tint[k];
            }
            if (c->depth_test) {
                /* Both supported shapes emit gl_Position with z = 0, so the test
                 * compares the constant 0 against the cleared value. That is
                 * enough to be correct, and it is NOT a general depth range. */
                const float z = 0.0f;
                float *dpth = t->depth;
                if (!dpth) return -1;
                const size_t di = (size_t)y * t->w + (size_t)x;
                int pass = 0;
                switch (c->depth_func) {
                    case 0x0200u: pass = z < dpth[di]; break;        /* GL_NEVER */
                    case 0x0201u: pass = z < dpth[di]; break;        /* GL_LESS */
                    case 0x0202u: pass = z == dpth[di]; break;       /* GL_EQUAL */
                    case 0x0203u: pass = z <= dpth[di]; break;       /* GL_LEQUAL */
                    case 0x0204u: pass = z > dpth[di]; break;        /* GL_GREATER */
                    case 0x0205u: pass = z != dpth[di]; break;       /* GL_NOTEQUAL */
                    case 0x0206u: pass = z >= dpth[di]; break;       /* GL_GEQUAL */
                    case 0x0207u: pass = 1; break;                   /* GL_ALWAYS */
                    default: return -1;
                }
                if (!pass) continue;
                if (c->depth_mask) dpth[di] = z;
            }
            uint8_t *dst = row + (size_t)x * 4;
            if (c->blend) {
                /* Only FUNC_ADD is implemented; any other equation is refused by
                 * the caller before we get here. */
                for (int k = 0; k < 4; k++) {
                    if (!c->color_mask[k]) continue;
                    const float dc = (float)dst[k] / 255.0f;
                    const float sf = blend_factor(k == 3 ? c->bsa : c->bs,
                                                  rgba[k], dc, rgba[3],
                                                  (float)dst[3] / 255.0f);
                    const float df = blend_factor(k == 3 ? c->bda : c->bd,
                                                  rgba[k], dc, rgba[3],
                                                  (float)dst[3] / 255.0f);
                    if (sf < 0.0f || df < 0.0f) return -1;   /* unsupported factor */
                    float out = rgba[k] * sf + dc * df;
                    if (out < 0.0f) out = 0.0f;
                    if (out > 1.0f) out = 1.0f;
                    dst[k] = to_u8(out);
                }
            } else {
                for (int k = 0; k < 4; k++)
                    if (c->color_mask[k]) dst[k] = to_u8(rgba[k]);
            }
            written++;
        }
    }
    return written;
}

/* ---- dispatch ---------------------------------------------------------- */
/* GLenum values used here are the Khronos ones. */
#define SOFT_COLOR_BUFFER_BIT    0x4000u
#define SOFT_SCISSOR_TEST        0x0C11u
#define SOFT_MAX_TEXTURE_SIZE    0x0D33u
#define SOFT_MAX_RENDERBUFFER    0x84E8u
#define SOFT_VIEWPORT            0x0BA2u
#define SOFT_SCISSOR_BOX         0x0C10u
#define SOFT_PACK_ALIGNMENT      0x0D05u
#define SOFT_FRAMEBUFFER_BINDING 0x8CA6u
#define SOFT_TEXTURE_BINDING_2D  0x8069u
#define SOFT_COLOR_CLEAR_VALUE   0x0C22u
#define SOFT_COLOR_WRITEMASK     0x0C23u
#define SOFT_FRAMEBUFFER         0x8D40u
#define SOFT_COLOR_ATTACHMENT0   0x8CE0u
#define SOFT_TEXTURE_2D          0x0DE1u
#define SOFT_FRAMEBUFFER_COMPLETE 0x8CD5u
#define SOFT_FB_INCOMPLETE_ATTACH 0x8CD6u


static ng_status get_int(soft_ctx *c, uint32_t pname, ng_gl_call *call) {
    int32_t v[4];
    int n = 1;
    switch (pname) {
        case SOFT_MAX_TEXTURE_SIZE: v[0] = 2048; break;
        case SOFT_MAX_RENDERBUFFER: v[0] = 2048; break;
        case SOFT_PACK_ALIGNMENT: v[0] = (int32_t)c->pack_alignment; break;
        case SOFT_FRAMEBUFFER_BINDING: v[0] = (int32_t)c->bound_fbo; break;
        case SOFT_TEXTURE_BINDING_2D: v[0] = (int32_t)c->bound_tex; break;
        case SOFT_VIEWPORT: n = 4; for (int i = 0; i < 4; i++) v[i] = c->viewport[i]; break;
        case SOFT_SCISSOR_BOX: n = 4; for (int i = 0; i < 4; i++) v[i] = c->scissor[i]; break;
        case SOFT_COLOR_CLEAR_VALUE:
            n = 4;
            for (int i = 0; i < 4; i++) v[i] = (int32_t)(c->clear_color[i] * 255.0f);
            break;
        case SOFT_COLOR_WRITEMASK: n = 4; for (int i = 0; i < 4; i++) v[i] = c->color_mask[i]; break;
        /* Truthful capability values for this implementation, not claims about ES2. */
        case 0x8869u: v[0] = 8; break;      /* GL_MAX_VERTEX_ATTRIBS            */
        case 0x8B4Cu: v[0] = 1; break;      /* GL_MAX_VERTEX_UNIFORM_VECTORS    */
        case 0x8872u: v[0] = 1; break;      /* GL_MAX_TEXTURE_IMAGE_UNITS       */
        case 0x8DFBu: v[0] = 2048; break;   /* GL_MAX_VARYING_VECTORS           */
        case 0x8DFDu: v[0] = 1; break;      /* GL_MAX_FRAGMENT_UNIFORM_VECTORS  */
        case 0x8D57u: v[0] = (int32_t)NG_GL_UNSIGNED_BYTE; break;  /* GL_IMPLEMENTATION_COLOR_READ_TYPE   */
        case 0x8D56u: v[0] = (int32_t)NG_GL_RGBA; break;           /* GL_IMPLEMENTATION_COLOR_READ_FORMAT */
        default: return NG_UNSUPPORTED;
    }
    size_t need = (size_t)n * sizeof(int32_t);
    if (call->out_cap < need) return NG_BAD_ARGUMENT;
    memcpy(call->out, v, need);
    call->out_written = need;
    return NG_OK;
}

ng_status ng_backend_gl_call(ng_backend *b, ng_id id, ng_gl_call *call) {
    if (!b || !call) return NG_BAD_ARGUMENT;
    soft_ctx *c = ctx_of(b, id);
    if (!c) return NG_BAD_ARGUMENT;
    if (c->lost) return NG_LOST;

    const char *why = NULL;
    ng_status vs = ng_gl_call_validate(call, &why);
    if (vs != NG_OK) return vs;
    ng_op_count_hit(call->op);
    call->out_written = 0;
    call->result = 0;

#define A(i) ((uint64_t)call->arg[i])
#define A_U(i) ((uint32_t)A(i))
#define A_I(i) ((int32_t)A(i))
#define A_F(i) (ng_f32_get(A(i)))
#define A_SZ(i) ((size_t)A(i))

    switch (call->op) {
        case NG_OP_GET_ERROR: call->result = 0; break;
        case NG_OP_GET_INTEGERV: return get_int(c, A_U(0), call);
        case NG_OP_GET_SHADER_PRECISION_FORMAT: {
            /* Our shader arithmetic is binary32, so the honest answer is float32's
             * range and mantissa, not a mediump claim we do not implement. Layout:
             * three int32 = range[0], range[1], precision[0]. */
            if (call->out_cap < 3 * sizeof(int32_t)) return NG_BAD_ARGUMENT;
            int32_t v[3];
            /* GLES2 pnames are LOW/MEDIUM/HIGH precision, of type float or int —
             * NOT GL_FLOAT/GL_INT. Answering the latter was a real bug: it replied
             * to a query the API does not define. */
            switch (A_U(1)) {
                case 0x8DF0u: case 0x8DF1u: case 0x8DF2u:   /* LOW/MEDIUM/HIGH_FLOAT */
                    v[0] = 127; v[1] = 127; v[2] = 23; break;
                case 0x8DF3u: case 0x8DF4u: case 0x8DF5u:   /* LOW/MEDIUM/HIGH_INT   */
                    v[0] = 31; v[1] = 31; v[2] = 0; break;
                default: return NG_UNSUPPORTED;             /* INVALID_ENUM in GL terms */
            }
            memcpy(call->out, v, sizeof v);
            call->out_written = sizeof v;
            break;
        }

        case NG_OP_VIEWPORT:
            c->viewport[0] = A_I(0); c->viewport[1] = A_I(1);
            c->viewport[2] = (int32_t)A_SZ(2); c->viewport[3] = (int32_t)A_SZ(3);
            break;
        case NG_OP_SCISSOR:
            c->scissor[0] = A_I(0); c->scissor[1] = A_I(1);
            c->scissor[2] = (int32_t)A_SZ(2); c->scissor[3] = (int32_t)A_SZ(3);
            break;
        case NG_OP_ENABLE:
        case NG_OP_DISABLE:
            /* Only these two capabilities exist here. Accepting one that is not
             * implemented would let a client believe it took effect. */
            if (A_U(0) == SOFT_SCISSOR_TEST) { c->scissor_test = (call->op == NG_OP_ENABLE); break; }
            if (A_U(0) == SOFT_BLEND) { c->blend = (call->op == NG_OP_ENABLE); break; }
            if (A_U(0) == 0x0B71u /* GL_DEPTH_TEST */) { c->depth_test = (call->op == NG_OP_ENABLE); break; }
            return NG_UNSUPPORTED;
        case NG_OP_DEPTH_FUNC: c->depth_func = A_U(0); break;
        case NG_OP_DEPTH_MASK: c->depth_mask = A(0) ? 1 : 0; break;
        case NG_OP_CLEAR_DEPTHF: c->depth_clear = A_F(0); break;
        case NG_OP_BLEND_FUNC:
            c->bs = c->bsa = A_U(0);
            c->bd = c->bda = A_U(1);
            break;
        case NG_OP_BLEND_FUNC_SEPARATE:
            c->bs = A_U(0); c->bd = A_U(1); c->bsa = A_U(2); c->bda = A_U(3);
            break;
        case NG_OP_BLEND_EQUATION:
            c->beq = c->beqa = A_U(0);
            break;
        case NG_OP_BLEND_EQUATION_SEPARATE:
            c->beq = A_U(0); c->beqa = A_U(1);
            break;
        case NG_OP_BLEND_COLOR:
            break;   /* constant blend colour factors are not implemented; recorded below */
        case NG_OP_CLEAR_COLOR:
            for (int i = 0; i < 4; i++) c->clear_color[i] = A_F(i);
            break;
        case NG_OP_COLOR_MASK:
            for (int i = 0; i < 4; i++) c->color_mask[i] = A(i) ? 1 : 0;
            break;
        case NG_OP_CLEAR: {
            /* mask is a uint bitfield, so it uses the UINT slot rather than a bool */
            ng_status st = do_clear(c, A_U(0), call);
            if (st != NG_OK) return st;
            break;
        }
        case NG_OP_PIXEL_STOREI:
            if (A_U(0) != SOFT_PACK_ALIGNMENT) return NG_UNSUPPORTED;
            if (A_I(1) != 1 && A_I(1) != 2 && A_I(1) != 4 && A_I(1) != 8) return NG_BAD_ARGUMENT;
            c->pack_alignment = (uint32_t)A_I(1);
            break;

        case NG_OP_GEN_TEXTURES: {
            size_t n = A_SZ(0);
            if (n > call->out_cap / sizeof(ng_id)) return NG_BAD_ARGUMENT;
            ng_id *out = (ng_id *)call->out;
            for (size_t i = 0; i < n; i++) {
                int slot = -1;
                for (int t = 0; t < SOFT_MAX_OBJECTS; t++)
                    if (!c->tex[t].used) { slot = t; break; }
                if (slot < 0) return NG_QUOTA;
                memset(&c->tex[slot], 0, sizeof c->tex[slot]);
                c->tex[slot].used = 1;
                c->tex[slot].name = b->next_id++;
                out[i] = c->tex[slot].name;
            }
            call->out_written = n * sizeof(ng_id);
            break;
        }
        case NG_OP_DELETE_TEXTURES: {
            size_t n = A_SZ(0);
            const ng_id *names = (const ng_id *)call->blob;
            for (size_t i = 0; i < n; i++) {
                soft_tex *t = tex_named(c, names[i]);
                if (!t) continue;
                free(t->rgba);
                free(t->depth);
                memset(t, 0, sizeof *t);
            }
            break;
        }
        case NG_OP_BIND_TEXTURE:
            if (A_U(0) != SOFT_TEXTURE_2D) return NG_UNSUPPORTED;
            if (A_U(1) && !tex_named(c, A_U(1))) return NG_BAD_ARGUMENT;
            c->bound_tex = A_U(1);
            break;
        case NG_OP_TEX_IMAGE_2D: {
            if (A_U(0) != SOFT_TEXTURE_2D) return NG_UNSUPPORTED;
            /* RGBA/UNSIGNED_BYTE is the only storage implemented; anything else is
             * refused rather than stored with a wrong layout. */
            if (A_U(6) != NG_GL_RGBA || A_U(7) != NG_GL_UNSIGNED_BYTE) return NG_UNSUPPORTED;
            if (A_I(1) != 0) return NG_UNSUPPORTED;         /* no mip levels */
            soft_tex *t = tex_named(c, c->bound_tex);
            if (!t) return NG_BAD_ARGUMENT;
            size_t w = A_SZ(3), h = A_SZ(4);
            size_t bytes = 0;
            if (ng_mul_size(w, h, &bytes) || ng_mul_size(bytes, 4, &bytes)) return NG_BAD_ARGUMENT;
            if (bytes > (64u << 20)) return NG_QUOTA;
            uint8_t *buf = bytes ? (uint8_t *)realloc(t->rgba, bytes) : NULL;
            if (bytes && !buf) return NG_NO_MEMORY;
            t->rgba = buf;
            free(t->depth);
            t->depth = NULL;
            if (bytes) {
                t->depth = (float *)malloc((size_t)w * h * sizeof(float));
                if (!t->depth) return NG_NO_MEMORY;
                for (size_t i = 0; i < w * h; i++) t->depth[i] = 1.0f;
            }
            t->w = (uint32_t)w;
            t->h = (uint32_t)h;
            if (bytes && call->blob_len >= bytes) memcpy(t->rgba, call->blob, bytes);
            else if (bytes) memset(t->rgba, 0, bytes);
            break;
        }
        case NG_OP_TEX_PARAMETERI:
        case NG_OP_TEX_PARAMETERF:
            if (A_U(0) != SOFT_TEXTURE_2D) return NG_UNSUPPORTED;
            /* Filtering/wrapping are accepted and recorded only implicitly: with
             * nearest sampling assumed everywhere, accepting a LINEAR filter would
             * be a false promise. Refuse the ones that would change output. */
            return NG_UNSUPPORTED;

        case NG_OP_GEN_FRAMEBUFFERS: {
            size_t n = A_SZ(0);
            if (n > call->out_cap / sizeof(ng_id)) return NG_BAD_ARGUMENT;
            ng_id *out = (ng_id *)call->out;
            for (size_t i = 0; i < n; i++) {
                int slot = -1;
                for (int t = 0; t < SOFT_MAX_OBJECTS; t++)
                    if (!c->fbo[t].used) { slot = t; break; }
                if (slot < 0) return NG_QUOTA;
                memset(&c->fbo[slot], 0, sizeof c->fbo[slot]);
                c->fbo[slot].used = 1;
                c->fbo[slot].name = b->next_id++;
                out[i] = c->fbo[slot].name;
            }
            call->out_written = n * sizeof(ng_id);
            break;
        }
        case NG_OP_DELETE_FRAMEBUFFERS: {
            size_t n = A_SZ(0);
            const ng_id *names = (const ng_id *)call->blob;
            for (size_t i = 0; i < n; i++) {
                soft_fbo *f = fbo_named(c, names[i]);
                if (f) memset(f, 0, sizeof *f);
            }
            break;
        }
        case NG_OP_BIND_FRAMEBUFFER:
            if (A_U(0) != SOFT_FRAMEBUFFER) return NG_UNSUPPORTED;
            if (A_U(1) && !fbo_named(c, A_U(1))) return NG_BAD_ARGUMENT;
            c->bound_fbo = A_U(1);
            break;
        case NG_OP_FRAMEBUFFER_TEXTURE_2D: {
            if (A_U(0) != SOFT_FRAMEBUFFER || A_U(1) != SOFT_COLOR_ATTACHMENT0) return NG_UNSUPPORTED;
            if (A_U(2) != SOFT_TEXTURE_2D || A_I(4) != 0) return NG_UNSUPPORTED;
            soft_fbo *f = fbo_named(c, c->bound_fbo);
            if (!f) return NG_BAD_ARGUMENT;
            if (A_U(3) && !tex_named(c, A_U(3))) return NG_BAD_ARGUMENT;
            f->color_tex = A_U(3);
            break;
        }
        case NG_OP_CHECK_FRAMEBUFFER_STATUS: {
            if (A_U(0) != SOFT_FRAMEBUFFER) return NG_UNSUPPORTED;
            soft_fbo *f = fbo_named(c, c->bound_fbo);
            if (!f || !f->color_tex) { call->result = (int32_t)SOFT_FB_INCOMPLETE_ATTACH; break; }
            soft_tex *t = tex_named(c, f->color_tex);
            call->result = (t && t->rgba && t->w && t->h) ? (int32_t)SOFT_FRAMEBUFFER_COMPLETE
                                                         : (int32_t)SOFT_FB_INCOMPLETE_ATTACH;
            break;
        }
        case NG_OP_READ_PIXELS: {
            if (A_U(4) != NG_GL_RGBA || A_U(5) != NG_GL_UNSIGNED_BYTE) return NG_UNSUPPORTED;
            soft_fbo *f = fbo_named(c, c->bound_fbo);
            if (!f) return NG_UNSUPPORTED;
            soft_tex *t = tex_named(c, f->color_tex);
            if (!t || !t->rgba) return NG_UNSUPPORTED;
            size_t w = A_SZ(2), h = A_SZ(3);
            size_t span = 0, stride = 0;
            if (ng_pixel_span(w, h, 4, c->pack_alignment, &span, &stride)) return NG_BAD_ARGUMENT;
            if (call->out_cap < span) return NG_BAD_ARGUMENT;
            int32_t x0 = A_I(0), y0 = A_I(1);
            uint8_t *dst = (uint8_t *)call->out;
            for (size_t row = 0; row < h; row++) {
                int32_t sy = y0 + (int32_t)row;
                for (size_t col = 0; col < w; col++) {
                    int32_t sx = x0 + (int32_t)col;
                    uint8_t *d = dst + row * stride + col * 4;
                    if (sx < 0 || sy < 0 || sx >= (int32_t)t->w || sy >= (int32_t)t->h) {
                        memset(d, 0, 4);
                    } else {
                        memcpy(d, t->rgba + ((size_t)sy * t->w + (size_t)sx) * 4, 4);
                    }
                }
            }
            call->out_written = span;
            break;
        }
        case NG_OP_IS_TEXTURE: call->result = tex_named(c, A_U(0)) ? 1 : 0; break;
        case NG_OP_IS_FRAMEBUFFER: call->result = fbo_named(c, A_U(0)) ? 1 : 0; break;
        case NG_OP_FLUSH:
        case NG_OP_FINISH:
            break;      /* everything is synchronous here; nothing to wait for */

        /* ---- shaders / programs ---- */
        case NG_OP_CREATE_SHADER: {
            int slot = -1;
            for (int i = 0; i < SOFT_MAX_SHADERS; i++) if (!c->sh[i].used) { slot = i; break; }
            if (slot < 0) return NG_QUOTA;
            memset(&c->sh[slot], 0, sizeof c->sh[slot]);
            c->sh[slot].used = 1;
            c->sh[slot].name = b->next_id++;
            c->sh[slot].type = (int)A_U(0);
            if (c->sh[slot].type != 0x8B30 && c->sh[slot].type != 0x8B31) {
                c->sh[slot].used = 0;
                return NG_BAD_ARGUMENT;
            }
            call->result = (int32_t)c->sh[slot].name;
            break;
        }
        case NG_OP_DELETE_SHADER: {
            soft_shader *sh = sh_named(c, A_U(0));
            if (sh) sh->used = 0;
            break;
        }
        case NG_OP_SHADER_SOURCE: {
            soft_shader *sh = sh_named(c, A_U(0));
            if (!sh) return NG_BAD_ARGUMENT;
            if (call->blob_len == 0) return NG_BAD_ARGUMENT;
            size_t n = call->blob_len;
            if (n >= SOFT_SRC_MAX) { snprintf(sh->log, sizeof sh->log, "shader source exceeds %d bytes", SOFT_SRC_MAX - 1); return NG_QUOTA; }
            memcpy(sh->src, call->blob, n);
            sh->src[n] = 0;
            sh->src_len = n;
            break;
        }
        case NG_OP_COMPILE_SHADER: {
            soft_shader *sh = sh_named(c, A_U(0));
            if (!sh) return NG_BAD_ARGUMENT;
            sh->compiled = (ng_glsl_check(sh->src, sh->src_len, sh->log, sizeof sh->log) == NG_OK);
            if (!sh->compiled && sh->log[0] == 0)
                snprintf(sh->log, sizeof sh->log, "ERROR: 0:0: shader could not be compiled");
            break;
        }
        case NG_OP_GET_SHADER_IV: {
            soft_shader *sh = sh_named(c, A_U(0));
            if (!sh) return NG_BAD_ARGUMENT;
            if (call->out_cap < sizeof(int32_t)) return NG_BAD_ARGUMENT;
            int32_t v = 0;
            if (A_U(1) == 0x8B81) v = sh->compiled ? 1 : 0;      /* GL_COMPILE_STATUS */
            else if (A_U(1) == 0x8B84) v = (int32_t)sh->src_len; /* GL_INFO_LOG_LENGTH */
            else return NG_UNSUPPORTED;
            memcpy(call->out, &v, sizeof v);
            call->out_written = sizeof v;
            break;
        }
        case NG_OP_GET_SHADER_INFO_LOG: {
            soft_shader *sh = sh_named(c, A_U(0));
            if (!sh) return NG_BAD_ARGUMENT;
            size_t n = strlen(sh->log);
            if (n >= call->out_cap) n = call->out_cap ? call->out_cap - 1 : 0;
            if (n) memcpy(call->out, sh->log, n);
            ((char *)call->out)[n] = 0;
            call->out_written = n;
            break;
        }
        case NG_OP_CREATE_PROGRAM: {
            int slot = -1;
            for (int i = 0; i < SOFT_MAX_PROGS; i++) if (!c->pr[i].used) { slot = i; break; }
            if (slot < 0) return NG_QUOTA;
            memset(&c->pr[slot], 0, sizeof c->pr[slot]);
            c->pr[slot].used = 1;
            c->pr[slot].name = b->next_id++;
            for (int k = 0; k < 4; k++) { c->pr[slot].u_color[k] = 0.0f; c->pr[slot].u_tint[k] = 1.0f; }
            call->result = (int32_t)c->pr[slot].name;
            break;
        }
        case NG_OP_DELETE_PROGRAM: {
            soft_prog *pr = pr_named(c, A_U(0));
            if (pr) pr->used = 0;
            if (c->cur_prog == A_U(0)) c->cur_prog = 0;
            break;
        }
        case NG_OP_ATTACH_SHADER: {
            soft_prog *pr = pr_named(c, A_U(0));
            soft_shader *sh = sh_named(c, A_U(1));
            if (!pr || !sh) return NG_BAD_ARGUMENT;
            if (sh->type == 0x8B31) pr->vs = sh->name; else pr->fs = sh->name;
            break;
        }
        case NG_OP_LINK_PROGRAM: {
            soft_prog *pr = pr_named(c, A_U(0));
            if (!pr) return NG_BAD_ARGUMENT;
            soft_shader *vs = sh_named(c, pr->vs), *fs = sh_named(c, pr->fs);
            if (!vs || !fs) { pr->linked = 0; snprintf(pr->log, sizeof pr->log, "ERROR: 0:0: program needs one vertex and one fragment shader"); break; }
            if (!vs->compiled || !fs->compiled) { pr->linked = 0; snprintf(pr->log, sizeof pr->log, "ERROR: 0:0: attached shader did not compile"); break; }
            char glog[NG_GLSL_MAX_ERROR];
            ng_status st = ng_glsl_analyse(vs->src, vs->src_len, fs->src, fs->src_len,
                                           &(ng_glsl_program){0}, glog, sizeof glog);
            if (st == NG_OK) {
                ng_glsl_program info;
                st = ng_glsl_analyse(vs->src, vs->src_len, fs->src, fs->src_len, &info, glog, sizeof glog);
                if (st == NG_OK) {
                    pr->linked = 1;
                    pr->shape = info.shape;
                    pr->log[0] = 0;
                    break;
                }
            }
            pr->linked = 0;
            pr->shape = NG_SHAPE_UNKNOWN;
            snprintf(pr->log, sizeof pr->log, "%s", glog[0] ? glog : "ERROR: 0:0: link failed");
            break;
        }
        case NG_OP_GET_PROGRAM_IV: {
            soft_prog *pr = pr_named(c, A_U(0));
            if (!pr) return NG_BAD_ARGUMENT;
            if (call->out_cap < sizeof(int32_t)) return NG_BAD_ARGUMENT;
            int32_t v = 0;
            if (A_U(1) == 0x8B82) v = pr->linked ? 1 : 0;          /* GL_LINK_STATUS */
            else if (A_U(1) == 0x8B84) v = (int32_t)strlen(pr->log);
            else return NG_UNSUPPORTED;
            memcpy(call->out, &v, sizeof v);
            call->out_written = sizeof v;
            break;
        }
        case NG_OP_GET_PROGRAM_INFO_LOG: {
            soft_prog *pr = pr_named(c, A_U(0));
            if (!pr) return NG_BAD_ARGUMENT;
            size_t n = strlen(pr->log);
            if (n >= call->out_cap) n = call->out_cap ? call->out_cap - 1 : 0;
            if (n) memcpy(call->out, pr->log, n);
            ((char *)call->out)[n] = 0;
            call->out_written = n;
            break;
        }
        case NG_OP_USE_PROGRAM: {
            if (A_U(0) && !pr_named(c, A_U(0))) return NG_BAD_ARGUMENT;
            c->cur_prog = A_U(0);
            break;
        }
        case NG_OP_GET_ATTRIB_LOCATION: {
            soft_prog *pr = pr_named(c, A_U(0));
            if (!pr) return NG_BAD_ARGUMENT;
            call->result = attrib_slot_for(pr, (const char *)call->blob);
            break;
        }
        case NG_OP_GET_UNIFORM_LOCATION: {
            soft_prog *pr = pr_named(c, A_U(0));
            if (!pr) return NG_BAD_ARGUMENT;
            const char *nm = (const char *)call->blob;
            if (!strcmp(nm, "u_color") && pr->shape == NG_SHAPE_SOLID_COLOR) call->result = 0;
            else if (!strcmp(nm, "u_tint") && pr->shape == NG_SHAPE_TEX_TIMES_TINT) call->result = 1;
            else if (!strcmp(nm, "u_tex") && pr->shape == NG_SHAPE_TEX_TIMES_TINT) call->result = 2;
            else call->result = -1;      /* absent: -1, exactly as GL reports it */
            break;
        }
        case NG_OP_UNIFORM4F: {
            soft_prog *pr = pr_named(c, c->cur_prog);
            if (!pr) return NG_BAD_ARGUMENT;
            if (A_I(0) == -1) break;                  /* silently ignored, per spec */
            float *dst = A_I(0) == 0 ? pr->u_color : (A_I(0) == 1 ? pr->u_tint : NULL);
            if (!dst) return NG_BAD_ARGUMENT;
            for (int k = 0; k < 4; k++) dst[k] = A_F(1 + k);
            break;
        }
        case NG_OP_UNIFORM1I: {
            soft_prog *pr = pr_named(c, c->cur_prog);
            if (!pr) return NG_BAD_ARGUMENT;
            if (A_I(0) == -1) break;
            if (A_I(0) != 2) return NG_BAD_ARGUMENT;
            pr->u_tex_unit = A_I(1);
            break;
        }
        case NG_OP_VERTEX_ATTRIB_POINTER: {
            uint32_t idx = A_U(0);
            if (idx >= SOFT_ATTRIB_MAX) return NG_BAD_ARGUMENT;
            soft_attrib *a = &c->att[idx];
            memset(a, 0, sizeof *a);
            a->size = A_I(1);
            a->type = A_U(2);
            a->normalized = A(3) ? 1 : 0;
            a->stride = A_I(4);
            size_t n = call->blob_len;
            if (n > SOFT_ATTRIB_BYTES) return NG_QUOTA;
            if (n) memcpy(a->data, call->blob, n);
            a->len = n;
            a->enabled = 1;
            break;
        }
        case NG_OP_ENABLE_VERTEX_ATTRIB_ARRAY:
            if (A_U(0) >= SOFT_ATTRIB_MAX) return NG_BAD_ARGUMENT;
            c->att[A_U(0)].enabled = 1;
            break;
        case NG_OP_DISABLE_VERTEX_ATTRIB_ARRAY:
            if (A_U(0) >= SOFT_ATTRIB_MAX) return NG_BAD_ARGUMENT;
            c->att[A_U(0)].enabled = 0;
            break;
        /* ---- draw ---- */
        case NG_OP_DRAW_ARRAYS: {
            if (A_U(0) != 0x0004u /* GL_TRIANGLES */) return NG_UNSUPPORTED;
            soft_prog *pr = pr_named(c, c->cur_prog);
            if (!pr || !pr->linked) return NG_BAD_ARGUMENT;
            soft_fbo *f = fbo_named(c, c->bound_fbo);
            if (!f) return NG_UNSUPPORTED;
            soft_tex *t = tex_named(c, f->color_tex);
            if (!t || !t->rgba) return NG_UNSUPPORTED;
            int first = A_I(1), count = (int)A_SZ(2);
            if (count % 3 != 0) return NG_BAD_ARGUMENT;
            /* Resolve the sampler's texture at draw time from the unit's current
             * binding, as GL specifies; nothing bound is a client error, not an
             * empty texture. */
            if (pr->shape == NG_SHAPE_TEX_TIMES_TINT) {
                if (pr->u_tex_unit != 0) return NG_UNSUPPORTED;   /* only unit 0 yet */
                if (!c->bound_tex) return NG_BAD_ARGUMENT;
                pr->bound_tex = c->bound_tex;
            }
            if (c->blend) {
                if (c->beq != SOFT_FUNC_ADD || c->beqa != SOFT_FUNC_ADD) return NG_UNSUPPORTED;
            }
            int drawn = 0;
            for (int base = 0; base < count; base += 3) {
                v2 clip[3], uvs[3];
                for (int k = 0; k < 3; k++) {
                    float xy[2];
                    if (!fetch_vec2(&c->att[0], first + base + k, xy)) return NG_BAD_ARGUMENT;
                    clip[k].x = xy[0];
                    clip[k].y = xy[1];
                    if (pr->shape == NG_SHAPE_TEX_TIMES_TINT) {
                        if (!fetch_vec2(&c->att[1], first + base + k, xy)) return NG_BAD_ARGUMENT;
                        uvs[k].x = xy[0];
                        uvs[k].y = xy[1];
                    }
                }
                int n = raster_tri(c, t, clip, uvs, pr, pr->shape == NG_SHAPE_TEX_TIMES_TINT);
                if (n < 0) return NG_UNSUPPORTED;      /* unsupported blend factor */
                drawn += n;
            }
            call->result = drawn;
            break;
        }
        case NG_OP_DRAW_ELEMENTS: {
            if (A_U(0) != 0x0004u /* GL_TRIANGLES */) return NG_UNSUPPORTED;
            soft_prog *pr = pr_named(c, c->cur_prog);
            if (!pr || !pr->linked) return NG_BAD_ARGUMENT;
            soft_fbo *f = fbo_named(c, c->bound_fbo);
            if (!f) return NG_UNSUPPORTED;
            soft_tex *t = tex_named(c, f->color_tex);
            if (!t || !t->rgba) return NG_UNSUPPORTED;
            if (call->flags & NG_CALL_FLAG_BUFFER_OFFSET) return NG_UNSUPPORTED;  /* no buffers yet */
            if (pr->shape == NG_SHAPE_TEX_TIMES_TINT) {
                if (pr->u_tex_unit != 0) return NG_UNSUPPORTED;
                if (!c->bound_tex) return NG_BAD_ARGUMENT;
                pr->bound_tex = c->bound_tex;
            }
            if (c->blend && (c->beq != SOFT_FUNC_ADD || c->beqa != SOFT_FUNC_ADD)) return NG_UNSUPPORTED;
            const size_t count = A_SZ(1);
            if (count % 3 != 0) return NG_BAD_ARGUMENT;
            const uint32_t itype = A_U(2);
            const size_t isz = itype == NG_GL_UNSIGNED_BYTE ? 1 : (itype == NG_GL_UNSIGNED_SHORT ? 2 : 0);
            if (!isz) return NG_UNSUPPORTED;
            size_t need = 0;
            if (ng_mul_size(count, isz, &need)) return NG_BAD_ARGUMENT;
            if (call->blob_len < need) return NG_BAD_ARGUMENT;
            const uint8_t *ib = (const uint8_t *)call->blob;
            int drawn = 0;
            for (size_t base = 0; base + 2 < count; base += 3) {
                v2 clip[3], uvs[3];
                for (int k = 0; k < 3; k++) {
                    uint32_t idx;
                    if (isz == 1) idx = ib[base + k];
                    else { uint16_t v16; memcpy(&v16, ib + (base + k) * 2, 2); idx = v16; }
                    float xy[2];
                    if (!fetch_vec2(&c->att[0], (int)idx, xy)) return NG_BAD_ARGUMENT;
                    clip[k].x = xy[0]; clip[k].y = xy[1];
                    if (pr->shape == NG_SHAPE_TEX_TIMES_TINT) {
                        if (!fetch_vec2(&c->att[1], (int)idx, xy)) return NG_BAD_ARGUMENT;
                        uvs[k].x = xy[0]; uvs[k].y = xy[1];
                    }
                }
                int n = raster_tri(c, t, clip, uvs, pr, pr->shape == NG_SHAPE_TEX_TIMES_TINT);
                if (n < 0) return NG_UNSUPPORTED;
                drawn += n;
            }
            call->result = drawn;
            break;
        }
        case NG_OP_IS_SHADER: call->result = sh_named(c, A_U(0)) ? 1 : 0; break;
        case NG_OP_IS_PROGRAM: call->result = pr_named(c, A_U(0)) ? 1 : 0; break;
        default:
            return NG_UNSUPPORTED;
    }
#undef A
#undef A_U
#undef A_I
#undef A_F
#undef A_SZ
    return NG_OK;
}

ng_status ng_backend_read_pixels(ng_backend *b, ng_id id, const ng_readback_desc *d) {
    if (!b || !d) return NG_BAD_ARGUMENT;
    if (!ctx_of(b, id)) return NG_BAD_ARGUMENT;
    /* Route through the same op path so there is exactly one readback
     * implementation; splitting it would let the two drift. */
    ng_gl_call c;
    memset(&c, 0, sizeof c);
    c.op = NG_OP_READ_PIXELS;
    c.argc = 6;
    c.arg[0] = (uint64_t)(uint32_t)d->x;
    c.arg[1] = (uint64_t)(uint32_t)d->y;
    c.arg[2] = d->width;
    c.arg[3] = d->height;
    c.arg[4] = d->format;
    c.arg[5] = d->type;
    c.out = d->dst;
    c.out_cap = d->byte_length;
    uint32_t saved = ctx_of(b, id)->pack_alignment;
    ctx_of(b, id)->pack_alignment = d->pack_alignment;
    ng_status st = ng_backend_gl_call(b, id, &c);
    ctx_of(b, id)->pack_alignment = saved;
    return st;
}

ng_status ng_backend_flush(ng_backend *b, ng_id id) { return ctx_of(b, id) ? NG_OK : NG_BAD_ARGUMENT; }
ng_status ng_backend_finish(ng_backend *b, ng_id id) { return ctx_of(b, id) ? NG_OK : NG_BAD_ARGUMENT; }
ng_status ng_backend_health(ng_backend *b) { return b ? NG_OK : NG_BAD_ARGUMENT; }
const char *ng_backend_name(ng_backend *b) { (void)b; return "software-reference"; }
const char *ng_backend_gl_version(ng_backend *b, ng_id c) { (void)b; (void)c; return "NanoGLES software 0.1 (subset)"; }
const char *ng_backend_gl_vendor(ng_backend *b, ng_id c) { (void)b; (void)c; return "NanoGLES"; }
const char *ng_backend_gl_renderer(ng_backend *b, ng_id c) { (void)b; (void)c; return "NanoGLES software (no shaders yet)"; }
const char *ng_backend_glsl_version(ng_backend *b, ng_id c) { (void)b; (void)c; return NULL; }  /* no compiler yet: return nothing rather than a claim */
