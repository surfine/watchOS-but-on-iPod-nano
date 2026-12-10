/* ng_frontend.h — portable NanoGLES frontend core.
 *
 * This is the platform-independent half of the frontend described in work order
 * §8.1: context registry, thread-local current context, generations, per-context
 * GL error state, and the rule that a context is current on at most one thread.
 * It knows nothing about EAGL, ObjC or armv7k, so the same code runs in the guest
 * and in a native unit test.
 *
 * What deliberately lives elsewhere:
 *   - the ObjC/EAGL seam (guest/ng_eagl.m) because it is target-specific;
 *   - GL state and semantics (the backend) — see docs/DECISIONS.md D-004, the
 *     frontend must not keep a second drifting copy of GL state.
 *
 * Error policy implemented here, per GLES2: an error is recorded once and stays
 * until glGetError observes it; further errors are discarded while a flag is
 * pending. That is why ng_frontend_set_error() refuses to overwrite.
 */
#ifndef NG_FRONTEND_H
#define NG_FRONTEND_H

#include <stdint.h>

#include "ng_backend.h"
#include "ng_ops.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NG_CTX_NONE 0u
#define NG_GL_NO_ERROR 0u

typedef uint32_t ng_ctx_id;

/* The frontend is a per-process singleton: an injected GL implementation is one
 * library, and pretending otherwise would only invite a second, drifting copy of
 * the registry. create() fails if one already exists; destroy() resets it. */
typedef struct ng_frontend ng_frontend;

ng_status ng_frontend_create(ng_backend *backend, ng_frontend **out);
void ng_frontend_destroy(ng_frontend *f);

/* ---- contexts ----------------------------------------------------------- */
typedef struct ng_frontend_ctx_info {
    ng_api api;
    ng_id share_group;
    uint32_t generation;
    int lost;
    int current_on_this_thread;
} ng_frontend_ctx_info;

/* Creates a context in the backend and registers it. On failure no id is
 * returned and nothing is retained. `share_group` 0 means "new group". */
ng_status ng_frontend_create_context(ng_frontend *f, ng_api api, ng_id share_group,
                                     ng_ctx_id *out);

/* Destroys the context and asks the backend to release it. Destroying an id that
 * no longer exists is NG_OK (idempotent), so callers need no bookkeeping. */
ng_status ng_frontend_destroy_context(ng_frontend *f, ng_ctx_id id);

/* Binds `id` as current on the calling thread; NG_CTX_NONE clears the binding.
 * Fails with NG_BAD_ARGUMENT when the context is bound to a *different* thread,
 * which is the EAGL rule rather than a convenience limit. */
ng_status ng_frontend_make_current(ng_frontend *f, ng_ctx_id id);

/* Current context on the calling thread, or NG_CTX_NONE. */
ng_ctx_id ng_frontend_current(ng_frontend *f);

/* Fills *out for a live context. NG_BAD_ARGUMENT for an unknown id; the caller
 * can use that to reject a stale guest name instead of aliasing a new object. */
ng_status ng_frontend_get_ctx_info(ng_frontend *f, ng_ctx_id id, ng_frontend_ctx_info *out);

/* Marks a context lost (backend disconnection, context reset). Its generation is
 * bumped, so any handle captured earlier fails instead of silently applying to a
 * recreated context. Subsequent GL calls on it return NG_LOST. */
ng_status ng_frontend_mark_lost(ng_frontend *f, ng_ctx_id id);

/* Number of live contexts; used by tests and by the shutdown path. */
size_t ng_frontend_context_count(ng_frontend *f);

/* ---- GL error state ----------------------------------------------------- */
/* Records `gl_error` if no error is pending; returns NG_OK. If one is already
 * pending the new one is discarded (GLES2 ordering), and NG_OK is still returned
 * because discarding is the specified behaviour, not a failure. */
ng_status ng_frontend_set_error(ng_frontend *f, ng_ctx_id id, uint32_t gl_error);

/* Observes and clears the flag, exactly like glGetError. An unknown or lost
 * context returns NG_GL_NO_ERROR but sets *valid to 0 so a caller cannot mistake
 * "no context" for "everything is fine" (work order §8.3.7). */
uint32_t ng_frontend_get_error(ng_frontend *f, ng_ctx_id id, int *valid);

/* ---- dispatch ----------------------------------------------------------- */
/* Validates the call, resolves the context, binds the backend current context if
 * this thread has a different one bound, and executes. A transport/backend
 * failure is returned as ng_status and never converted into a GL success. */
ng_status ng_frontend_gl_call(ng_frontend *f, ng_ctx_id id, ng_gl_call *call);

/* Readback through the same checks. */
ng_status ng_frontend_read_pixels(ng_frontend *f, ng_ctx_id id, const ng_readback_desc *d);

#ifdef __cplusplus
}
#endif
#endif /* NG_FRONTEND_H */
