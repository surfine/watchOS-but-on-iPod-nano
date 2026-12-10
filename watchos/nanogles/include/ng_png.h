/* ng_png.h — minimal RGBA8 PNG writer for test evidence.
 *
 * Deliberately tiny: no image library, no colour management, no scaling. Test
 * evidence must be the pixels the renderer produced, so the only transform here
 * is the row order the caller asks for. */
#ifndef NG_PNG_H
#define NG_PNG_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Writes a PNG from tightly packed RGBA8 rows. `flip_rows` != 0 writes them
 * top-to-bottom (the usual case for a GL bottom-up readback), 0 writes them in
 * the given order. Returns 0 on success. */
int ng_write_png_rgba8(const char *path, const uint8_t *rgba, uint32_t width,
                       uint32_t height, int flip_rows);

/* Writes a PPM (P6) for piping into other tools; same invariants. 0 on success. */
int ng_write_ppm_rgb8(const char *path, const uint8_t *rgba, uint32_t width,
                      uint32_t height, int flip_rows);

#ifdef __cplusplus
}
#endif
#endif /* NG_PNG_H */
