/* ng_surface.h — NanoGLES drawable/surface bookkeeping (producer side of NG-05).
 *
 * Deliberately independent of the stock EAGL drawable path, which is unreachable in
 * this build (PROGRESS NG-05a: nothing calls -renderbufferStorage:fromDrawable:
 * because F-008 leaves no face to create a CAEAGLLayer). This is the part NanoGLES
 * can build and test on its own: a buffer with a generation, a complete/dirty
 * state, a present step that hands a finished frame to a consumer, and explicit
 * rules for resize and stale frames.
 *
 * It is NOT presentation to the LCD. It is the ownership/synchronisation contract
 * that any consumer (compositor, readback, QMP) would be built on. docs/SURFACE-
 * CONTRACT.md records what is measured about the real one; this file implements the
 * parts that do not depend on those unknowns.
 */
#ifndef NG_SURFACE_H
#define NG_SURFACE_H

#include <stddef.h>
#include <stdint.h>

#include "ng_backend.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ng_surface ng_surface;

/* Only RGBA8 is implemented; anything else is refused rather than stored wrongly. */
typedef struct ng_surface_desc {
    uint32_t width, height;
    uint32_t format;      /* NG_SURF_RGBA8 */
    uint32_t stride;      /* 0 = tightly packed */
} ng_surface_desc;

#define NG_SURF_RGBA8 1u

ng_status ng_surface_create(const ng_surface_desc *d, ng_surface **out);
void ng_surface_destroy(ng_surface *s);

/* Back buffer the producer draws into. Invalid after ng_surface_present(). */
ng_status ng_surface_back(ng_surface *s, void **pixels, uint32_t *stride);

/* Front buffer a consumer reads. NULL until the first present. */
ng_status ng_surface_front(ng_surface *s, const void **pixels, uint32_t *stride,
                           uint32_t *generation);

/* Submits the back buffer as a completed frame.
 * - returns NG_BAD_ARGUMENT if nothing was drawn since the last present;
 * - increments the generation, so a consumer that cached the previous one can tell;
 * - makes the previous front available as the new back (double buffering);
 * - a resize invalidates both buffers and bumps the generation. */
ng_status ng_surface_present(ng_surface *s, uint32_t *out_generation);

/* Copies a finished RGBA8 image (rows top-to-bottom in the source are NOT assumed;
 * `flip` states the intent explicitly) into the back buffer, row by row with the
 * surface's own stride. This is the only way a rendered result reaches a surface:
 * there is no path where a draw writes the surface directly, so "present" always
 * receives bytes somebody deliberately copied.
 *
 * The source rectangle must fit the surface; a partial blit is refused rather than
 * silently clipped, because a silently clipped frame is a wrong frame that passes
 * every non-black check. */
ng_status ng_surface_blit(ng_surface *s, const void *src, uint32_t src_stride,
                          uint32_t src_w, uint32_t src_h, int flip_rows);

/* Reallocates both buffers; any in-flight generation becomes stale. */
ng_status ng_surface_resize(ng_surface *s, uint32_t width, uint32_t height);

/* A consumer acknowledges a generation it has finished with. Presenting with an
 * older generation than the one acknowledged is refused, which is how a stale
 * frame is prevented from overwriting a newer one. */
ng_status ng_surface_ack(ng_surface *s, uint32_t generation);

uint32_t ng_surface_generation(const ng_surface *s);
ng_status ng_surface_dims(const ng_surface *s, uint32_t *w, uint32_t *h, uint32_t *stride);

#ifdef __cplusplus
}
#endif
#endif /* NG_SURFACE_H */
