/* ng_checked.h — checked integer arithmetic for every untrusted size.
 *
 * GL parameters, wire lengths and guest-supplied counts are hostile inputs. Every
 * multiplication/addition that decides an allocation or a memory range goes
 * through these helpers, so an overflow is a returned error instead of a wrap.
 */
#ifndef NG_CHECKED_H
#define NG_CHECKED_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Returns 0 on success and writes the product; nonzero (and no write) on
 * overflow. */
int ng_mul_size(size_t a, size_t b, size_t *out);
int ng_add_size(size_t a, size_t b, size_t *out);

/* Rows padded to `alignment` (1,2,4,8 are the legal GL values; others are
 * rejected by the caller before this point). The required span EXCLUDES the
 * trailing padding after the final row, exactly as the spec's pixel-packing
 * rules describe: reading up to `align(row_bytes)` for every row including the
 * last is not required and must not be demanded of the caller.
 *
 * Returns 0 on success. `row_bytes` is the unpadded width of one row. */
int ng_pixel_span(size_t width, size_t height, size_t bytes_per_pixel,
                  size_t alignment, size_t *out_span, size_t *out_row_stride);

/* Bytes per pixel for the format/type pairs NanoGLES actually accepts.
 * Returns 0 for an unsupported pair (caller reports GL_INVALID_ENUM/GLES error
 * semantics itself; this helper never guesses). */
size_t ng_pixel_bytes(uint32_t format, uint32_t type);

/* GLES2 enums this helper needs, kept local so core/ stays GL-header-free. */
#define NG_GL_UNSIGNED_BYTE 0x1401u
#define NG_GL_UNSIGNED_SHORT 0x1403u
#define NG_GL_UNSIGNED_INT 0x1405u
#define NG_GL_FLOAT 0x1406u
#define NG_GL_RGBA 0x1908u
#define NG_GL_RGB 0x1907u
#define NG_GL_LUMINANCE_ALPHA 0x190Au
#define NG_GL_LUMINANCE 0x1909u
#define NG_GL_ALPHA 0x1906u
#define NG_GL_BGRA_EXT 0x80E1u
#define NG_GL_RGBA4 0x8056u
#define NG_GL_RGB5_A1 0x8057u
#define NG_GL_RGB565 0x8D62u
#define NG_GL_FLOAT_BYTES 4u

#ifdef __cplusplus
}
#endif
#endif /* NG_CHECKED_H */
