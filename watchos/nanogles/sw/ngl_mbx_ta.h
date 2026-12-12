/* ngl_mbx_ta.h - MBX Lite TA words for one textured, modulated quad, shared by the
 * host harness (tools/mbxhost) and the guest self-test (guest/ng_mbx.c), so both
 * feed the same words to the same renderer and must produce the same pixels.
 * Word meanings: nano7_mbxr.c header and tools/mbxhost/mbxhost.c build_ta();
 * vertex tags: n31_mbx_hw.c ~1172-1221 (0 = vertex follows, 3 = end of segment). */
#ifndef NGL_MBX_TA_H
#define NGL_MBX_TA_H
#include <stdint.h>
#include <string.h>

typedef struct ngm_quad {
    float x0, y0, x1, y1;   /* pixel rectangle, row 0 = v 0 side */
    uint8_t col[4][4];      /* RGBA per vertex: (x0,y0) (x1,y0) (x0,y1) (x1,y1) */
} ngm_quad;

/* Morton order with y in the low bit, the longer side's extra bits on top (nano7_mbxr.c twiddle) */
static inline unsigned ngm_twiddle(unsigned x, unsigned y, unsigned lw, unsigned lh)
{
    unsigned i = 0, b, o = 0, m = lw < lh ? lw : lh;
    for (b = 0; b < m; b++) { i |= ((y >> b) & 1u) << o++; i |= ((x >> b) & 1u) << o++; }
    if (lw > m) i |= (x >> m) << o; else if (lh > m) i |= (y >> m) << o;
    return i;
}

/* RGBA bytes -> ARGB8888 word (memory order B, G, R, A) */
static inline uint32_t ngm_argb(const uint8_t *p)
{
    return (uint32_t)p[3] << 24 | (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2];
}

static inline unsigned ngm_log2_ceil(unsigned v) { unsigned l = 0; while ((1u << l) < v) l++; return l < 3 ? 3 : l; }

/* POT copy of a w x h RGBA image into a twiddled (1<<lw) x (1<<lh) ARGB array, padded with the
 * edge. Morton order is separable (index = twiddle(x,0) | twiddle(0,y)), so two per-axis tables
 * replace the per-texel bit loop. fw x fh (<= the POT size) limits the filled region: a clamped
 * bilinear quad with uv in [0,1] reads at most texel w (one pad column) and row h. */
static inline void ngm_pot_copy_part(uint32_t *dst, const uint8_t *img, unsigned w, unsigned h, unsigned fw, unsigned fh)
{
    static uint32_t tx[2048], ty[2048];
    static unsigned tlw = 99, tlh = 99;
    unsigned lw = ngm_log2_ceil(w), lh = ngm_log2_ceil(h), W = 1u << lw, H = 1u << lh, x, y;
    if (fw > W) fw = W;
    if (fh > H) fh = H;
    if (lw != tlw || lh != tlh) {
        for (x = 0; x < W; x++) tx[x] = ngm_twiddle(x, 0, lw, lh);
        for (y = 0; y < H; y++) ty[y] = ngm_twiddle(0, y, lw, lh);
        tlw = lw; tlh = lh;
    }
    for (y = 0; y < fh; y++) {
        const uint8_t *row = img + (unsigned long)(y < h ? y : h - 1) * w * 4;
        uint32_t *d = dst, yy = ty[y];
        for (x = 0; x < fw; x++) {
            const uint8_t *p = row + (unsigned long)(x < w ? x : w - 1) * 4;
            d[tx[x] | yy] = (uint32_t)p[3] << 24 | (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2];
        }
    }
}

static inline void ngm_pot_copy(uint32_t *dst, const uint8_t *img, unsigned w, unsigned h)
{
    ngm_pot_copy_part(dst, img, w, h, 1u << ngm_log2_ceil(w), 1u << ngm_log2_ceil(h));
}

/* layer words for a twiddled POT texture at GPU VA va (128-byte aligned), clamp S/T, bilinear */
static inline void ngm_layer_pot(unsigned w, unsigned h, uint32_t va, uint32_t *w0, uint32_t *w1)
{
    unsigned lw = ngm_log2_ceil(w), lh = ngm_log2_ceil(h);
    *w0 = 0xa0000000u | (lw - 3) << 24 | (lh - 3) << 20 | 0x19000u | 0x600u;
    *w1 = 0x92000000u | ((va >> 7) & 0x3ffffu);
}

static inline uint32_t ngm_fbits(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }

/* One draw: ISP opaque textured Gouraud, alpha test always, layer 0 MODULATE, format
 * pos3 + packed colour + uv2, strip. tagged: put the driver's vertex tags (0 before
 * each vertex, 3 after the last, then 0xf0000000) as the kernel's TA loop expects;
 * untagged is the form the renderer sees after the kernel strips them. Returns words. */
static inline unsigned ngm_build_ta_uv(uint32_t *s, float x0, float y0, float x1, float y1,
                                       const uint8_t col[4][4], const float u[4], const float v[4],
                                       uint32_t w0, uint32_t w1, int tagged)
{
    static const int cx[4] = { 0, 1, 0, 1 }, cy[4] = { 0, 0, 1, 1 };
    unsigned n = 0, i;
    s[n++] = 0x10000027u; s[n++] = 0x22620e80u; s[n++] = 0xe0000000u;
    s[n++] = w0; s[n++] = w1; s[n++] = 0x86084610u;
    s[n++] = 0x00002503u; s[n++] = 0x40020000u; s[n++] = 0xb00b0800u;
    for (i = 0; i < 4; i++) {
        const uint8_t *c = col[i];
        if (tagged) s[n++] = 0x00000000u;
        s[n++] = ngm_fbits(cx[i] ? x1 : x0);
        s[n++] = ngm_fbits(cy[i] ? y1 : y0);
        s[n++] = ngm_fbits(0.f);
        s[n++] = (uint32_t)c[3] << 24 | (uint32_t)c[2] << 16 | (uint32_t)c[1] << 8 | c[0];
        s[n++] = ngm_fbits(u[i]);
        s[n++] = ngm_fbits(v[i]);
    }
    if (tagged) { s[n++] = 0x00000003u; s[n++] = 0xf0000000u; }
    return n;
}

static inline unsigned ngm_build_ta(uint32_t *s, const ngm_quad *q, uint32_t w0, uint32_t w1,
                                    float umax, float vmax, int tagged)
{
    const float u[4] = { 0.f, umax, 0.f, umax }, v[4] = { 0.f, 0.f, vmax, vmax };
    return ngm_build_ta_uv(s, q->x0, q->y0, q->x1, q->y1, q->col, u, v, w0, w1, tagged);
}

/* the self-test case: mbxhost [3b] (314x314 random texels seed 13, face quad (-2,-2)-(239,239),
 * per-vertex colours from seed 1000, POT copy 512x512) */
static inline unsigned ngm_rnd(unsigned *st) { *st = *st * 1103515245u + 12345u; return *st >> 8; }

static inline void ngm_selftest_image(uint8_t *img /* 314*314*4 */)
{
    unsigned st = 13, i;
    for (i = 0; i < 314u * 314u * 4u; i++) img[i] = (uint8_t)ngm_rnd(&st);
}

static inline void ngm_selftest_quad(ngm_quad *q)
{
    unsigned st = 1000; int v, k;
    q->x0 = -2; q->y0 = -2; q->x1 = 239; q->y1 = 239;
    for (v = 0; v < 4; v++) for (k = 0; k < 4; k++) q->col[v][k] = (uint8_t)(51 + ngm_rnd(&st) % 205);
}

static inline uint32_t ngm_fnv(const uint32_t *p, unsigned n)
{
    uint32_t h = 2166136261u; unsigned i, b;
    for (i = 0; i < n; i++) for (b = 0; b < 32; b += 8) { h ^= (p[i] >> b) & 0xffu; h *= 16777619u; }
    return h;
}
#endif
