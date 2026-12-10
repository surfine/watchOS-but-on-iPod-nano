/* ng_surface.c — see include/ng_surface.h. Portable C, no GL, no ObjC. */
#include "ng_surface.h"

#include <stdlib.h>
#include <string.h>

#include "ng_checked.h"

struct ng_surface {
    uint32_t w, h, stride;
    uint8_t *buf[2];
    int back;             /* index of the buffer the producer draws into */
    int has_front;
    int dirty;            /* the back buffer has been drawn since the last present */
    uint32_t generation;
    uint32_t acked;
};

static ng_status alloc_buf(ng_surface *s, uint32_t w, uint32_t h, uint32_t stride) {
    size_t rowbytes = 0, total = 0;
    if (ng_mul_size(w, 4, &rowbytes)) return NG_BAD_ARGUMENT;
    size_t st = stride ? stride : rowbytes;
    if (st < rowbytes) return NG_BAD_ARGUMENT;
    if (ng_mul_size(st, h, &total)) return NG_BAD_ARGUMENT;
    if (total > (64u << 20)) return NG_QUOTA;
    for (int i = 0; i < 2; i++) {
        free(s->buf[i]);
        s->buf[i] = (uint8_t *)calloc(1, total);
        if (!s->buf[i]) {
            free(s->buf[0]); s->buf[0] = NULL;
            free(s->buf[1]); s->buf[1] = NULL;
            return NG_NO_MEMORY;
        }
    }
    s->w = w; s->h = h; s->stride = (uint32_t)st;
    return NG_OK;
}

ng_status ng_surface_create(const ng_surface_desc *d, ng_surface **out) {
    if (!d || !out || !d->width || !d->height) return NG_BAD_ARGUMENT;
    if (d->format != NG_SURF_RGBA8) return NG_UNSUPPORTED;
    ng_surface *s = (ng_surface *)calloc(1, sizeof *s);
    if (!s) return NG_NO_MEMORY;
    ng_status st = alloc_buf(s, d->width, d->height, d->stride);
    if (st != NG_OK) { free(s); return st; }
    s->back = 0;
    s->has_front = 0;
    s->dirty = 0;
    s->generation = 1;
    *out = s;
    return NG_OK;
}

void ng_surface_destroy(ng_surface *s) {
    if (!s) return;
    free(s->buf[0]);
    free(s->buf[1]);
    free(s);
}

ng_status ng_surface_back(ng_surface *s, void **pixels, uint32_t *stride) {
    if (!s || !pixels) return NG_BAD_ARGUMENT;
    *pixels = s->buf[s->back];
    if (stride) *stride = s->stride;
    s->dirty = 1;      /* drawing into it is what makes it dirty; be conservative */
    return NG_OK;
}

ng_status ng_surface_front(ng_surface *s, const void **pixels, uint32_t *stride,
                           uint32_t *generation) {
    if (!s || !pixels) return NG_BAD_ARGUMENT;
    if (!s->has_front) return NG_BAD_ARGUMENT;
    *pixels = s->buf[s->back ? 0 : 1];
    if (stride) *stride = s->stride;
    if (generation) *generation = s->generation;
    return NG_OK;
}

ng_status ng_surface_present(ng_surface *s, uint32_t *out_generation) {
    if (!s) return NG_BAD_ARGUMENT;
    if (!s->dirty) return NG_BAD_ARGUMENT;      /* nothing was drawn: refuse to "present" */
    /* The front becomes the buffer the producer just finished; the other becomes
     * the new back buffer. */
    s->back = s->back ? 0 : 1;
    s->has_front = 1;
    s->dirty = 0;
    if (s->generation != UINT32_MAX) s->generation++;
    if (out_generation) *out_generation = s->generation;
    return NG_OK;
}

ng_status ng_surface_blit(ng_surface *s, const void *src, uint32_t src_stride,
                          uint32_t src_w, uint32_t src_h, int flip_rows) {
    if (!s || !src) return NG_BAD_ARGUMENT;
    if (!src_w || !src_h) return NG_BAD_ARGUMENT;
    /* Refuse anything that is not exactly the surface size: a clipped frame is a
     * wrong frame that would still look plausible to a non-black check. */
    if (src_w != s->w || src_h != s->h) return NG_BAD_ARGUMENT;
    if (src_stride < src_w * 4u) return NG_BAD_ARGUMENT;
    const uint8_t *sp = (const uint8_t *)src;
    uint8_t *dp = s->buf[s->back];
    for (uint32_t y = 0; y < s->h; y++) {
        const uint32_t sy = flip_rows ? (s->h - 1 - y) : y;
        memcpy(dp + (size_t)y * s->stride, sp + (size_t)sy * src_stride, (size_t)s->w * 4u);
    }
    s->dirty = 1;
    return NG_OK;
}

ng_status ng_surface_resize(ng_surface *s, uint32_t width, uint32_t height) {
    if (!s || !width || !height) return NG_BAD_ARGUMENT;
    ng_status st = alloc_buf(s, width, height, 0);
    if (st != NG_OK) return st;
    /* Both buffers were replaced, so any frame a consumer holds is stale. */
    s->has_front = 0;
    s->dirty = 0;
    s->acked = 0;
    if (s->generation != UINT32_MAX) s->generation++;
    return NG_OK;
}

ng_status ng_surface_ack(ng_surface *s, uint32_t generation) {
    if (!s) return NG_BAD_ARGUMENT;
    if (!s->has_front) return NG_BAD_ARGUMENT;
    if (generation > s->generation) return NG_BAD_ARGUMENT;    /* from the future */
    if (generation < s->acked) return NG_BAD_ARGUMENT;         /* going backwards */
    s->acked = generation;
    return NG_OK;
}

uint32_t ng_surface_generation(const ng_surface *s) { return s ? s->generation : 0; }

ng_status ng_surface_dims(const ng_surface *s, uint32_t *w, uint32_t *h, uint32_t *stride) {
    if (!s) return NG_BAD_ARGUMENT;
    if (w) *w = s->w;
    if (h) *h = s->h;
    if (stride) *stride = s->stride;
    return NG_OK;
}
