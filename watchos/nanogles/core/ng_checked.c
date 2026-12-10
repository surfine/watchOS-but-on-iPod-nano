/* ng_checked.c — checked arithmetic and pixel-span math. Portable C. */
#include "ng_checked.h"

int ng_mul_size(size_t a, size_t b, size_t *out) {
    if (a != 0 && b > SIZE_MAX / a) return 1;
    *out = a * b;
    return 0;
}

int ng_add_size(size_t a, size_t b, size_t *out) {
    if (b > SIZE_MAX - a) return 1;
    *out = a + b;
    return 0;
}

int ng_pixel_span(size_t width, size_t height, size_t bytes_per_pixel,
                  size_t alignment, size_t *out_span, size_t *out_row_stride) {
    if (!out_span || !out_row_stride) return 1;
    if (alignment != 1 && alignment != 2 && alignment != 4 && alignment != 8) return 1;

    size_t row = 0;
    if (ng_mul_size(width, bytes_per_pixel, &row)) return 1;
    /* round the row up to the alignment boundary */
    size_t pad = row % alignment;
    if (pad != 0) {
        if (ng_add_size(row, alignment - pad, &row)) return 1;
    }
    *out_row_stride = row;

    if (height == 0 || width == 0) { *out_span = 0; return 0; }

    /* span = stride*(height-1) + unpadded_width_of_last_row */
    size_t body = 0, last = 0, total = 0;
    if (ng_mul_size(row, height - 1, &body)) return 1;
    if (ng_mul_size(width, bytes_per_pixel, &last)) return 1;
    if (ng_add_size(body, last, &total)) return 1;
    *out_span = total;
    return 0;
}

size_t ng_pixel_bytes(uint32_t format, uint32_t type) {
    size_t n = 0;      /* components */
    size_t c = 0;      /* bytes per component or per packed pixel */
    switch (format) {
        case NG_GL_RGBA: case NG_GL_BGRA_EXT: n = 4; break;
        case NG_GL_RGB: n = 3; break;
        case NG_GL_LUMINANCE_ALPHA: n = 2; break;
        case NG_GL_LUMINANCE: case NG_GL_ALPHA: n = 1; break;
        /* packed small formats: fixed size per pixel regardless of `type` */
        case NG_GL_RGBA4: case NG_GL_RGB5_A1: case NG_GL_RGB565: return 2;
        default: return 0;
    }
    switch (type) {
        case NG_GL_UNSIGNED_BYTE: c = 1; break;
        case NG_GL_UNSIGNED_SHORT: c = 2; break;
        case NG_GL_UNSIGNED_INT: c = 4; break;
        case NG_GL_FLOAT: c = NG_GL_FLOAT_BYTES; break;
        default: return 0;
    }
    /* RGBA/UNSIGNED_INT is not a legal ES2 readback pair, but it is legal for
     * some texture uploads. This helper reports the byte count only; whether the
     * pair is legal is the GL implementation's answer, not this helper's. */
    return n * c;
}
