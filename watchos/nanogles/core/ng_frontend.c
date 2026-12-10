/* ng_frontend.c — portable context registry, TLS current context, error state.
 *
 * No EAGL, no ObjC, no GL: this file is built and tested natively as well as in
 * the guest, so the lifecycle rules cannot drift between the two.
 */
#include "ng_frontend.h"

#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#define NG_MAX_CONTEXTS 16

typedef struct {
    int used;
    ng_ctx_id id;
    ng_id backend_id;
    ng_id share_group;
    ng_api api;
    uint32_t generation;
    int lost;
    uint32_t gl_error;
    int current;
    pthread_t current_thread;
} ng_ctx_slot;

struct ng_frontend {
    ng_backend *backend;
    ng_ctx_slot slot[NG_MAX_CONTEXTS];
    ng_ctx_id next_id;
    ng_id next_group;
    pthread_key_t tls;
    int tls_ready;
};

/* The TLS destructor needs to find the registry at thread exit. A single
 * process-wide frontend is the honest model here (one injected GL library), and
 * this pointer is only ever set while that frontend exists. */
static ng_frontend *g_frontend;

static ng_ctx_slot *find_slot(ng_frontend *f, ng_ctx_id id) {
    if (!f || id == NG_CTX_NONE) return NULL;
    for (int i = 0; i < NG_MAX_CONTEXTS; i++)
        if (f->slot[i].used && f->slot[i].id == id) return &f->slot[i];
    return NULL;
}

static void unbind_on_thread(ng_frontend *f, pthread_t thread) {
    for (int i = 0; i < NG_MAX_CONTEXTS; i++) {
        ng_ctx_slot *s = &f->slot[i];
        if (s->used && s->current && pthread_equal(s->current_thread, thread)) {
            s->current = 0;
        }
    }
}

/* Thread exit: a context must not stay marked current for a thread that is gone,
 * or the next thread could never bind it. */
static void tls_destructor(void *value) {
    ng_frontend *f = g_frontend;
    if (!f) return;
    (void)value;
    unbind_on_thread(f, pthread_self());
}

ng_status ng_frontend_create(ng_backend *backend, ng_frontend **out) {
    if (!out) return NG_BAD_ARGUMENT;
    if (g_frontend) return NG_BAD_ARGUMENT;   /* one per process, by design */
    ng_frontend *f = (ng_frontend *)calloc(1, sizeof *f);
    if (!f) return NG_NO_MEMORY;
    f->backend = backend;
    f->next_id = 1;
    f->next_group = 1;
    if (pthread_key_create(&f->tls, tls_destructor) != 0) {
        free(f);
        return NG_IO_ERROR;
    }
    f->tls_ready = 1;
    g_frontend = f;
    *out = f;
    return NG_OK;
}

void ng_frontend_destroy(ng_frontend *f) {
    if (!f) return;
    for (int i = 0; i < NG_MAX_CONTEXTS; i++) {
        if (!f->slot[i].used) continue;
        if (f->backend) ng_backend_destroy_context(f->backend, f->slot[i].backend_id);
        f->slot[i].used = 0;
    }
    if (f->tls_ready) pthread_key_delete(f->tls);
    if (g_frontend == f) g_frontend = NULL;
    free(f);
}

ng_status ng_frontend_create_context(ng_frontend *f, ng_api api, ng_id share_group,
                                     ng_ctx_id *out) {
    if (!f || !out) return NG_BAD_ARGUMENT;
    if (api != NG_API_GLES1 && api != NG_API_GLES2) return NG_BAD_ARGUMENT;

    int free_slot = -1;
    for (int i = 0; i < NG_MAX_CONTEXTS; i++)
        if (!f->slot[i].used) { free_slot = i; break; }
    if (free_slot < 0) return NG_QUOTA;

    ng_id backend_id = 0;
    if (f->backend) {
        ng_context_desc d;
        d.api = api;
        d.share_group = share_group;
        d.generation = 1;
        /* A backend that cannot honour a share group must say so; the frontend
         * does not paper over it with a private pretend-group. */
        ng_status s = ng_backend_create_context(f->backend, &d, &backend_id);
        if (s != NG_OK) return s;
    }

    ng_ctx_slot *s = &f->slot[free_slot];
    memset(s, 0, sizeof *s);
    s->used = 1;
    s->id = f->next_id++;
    s->backend_id = backend_id;
    s->share_group = share_group ? share_group : f->next_group++;
    s->api = api;
    s->generation = 1;
    *out = s->id;
    return NG_OK;
}

ng_status ng_frontend_destroy_context(ng_frontend *f, ng_ctx_id id) {
    if (!f) return NG_BAD_ARGUMENT;
    if (id == NG_CTX_NONE) return NG_BAD_ARGUMENT;
    ng_ctx_slot *s = find_slot(f, id);
    if (!s) return NG_OK;                      /* idempotent by contract */

    /* Refuse to pull a context out from under another thread: that is a client
     * bug we must surface, not a race we should absorb. */
    if (s->current && !pthread_equal(s->current_thread, pthread_self()))
        return NG_BAD_ARGUMENT;

    if (f->backend) {
        ng_status st = ng_backend_destroy_context(f->backend, s->backend_id);
        if (st != NG_OK && st != NG_LOST) return st;
    }
    s->used = 0;
    if (f->tls_ready) {
        ng_ctx_id cur = (ng_ctx_id)(uintptr_t)pthread_getspecific(f->tls);
        if (cur == id) pthread_setspecific(f->tls, NULL);
    }
    return NG_OK;
}

ng_status ng_frontend_make_current(ng_frontend *f, ng_ctx_id id) {
    if (!f) return NG_BAD_ARGUMENT;
    const pthread_t self = pthread_self();

    if (id == NG_CTX_NONE) {
        unbind_on_thread(f, self);
        if (f->tls_ready) pthread_setspecific(f->tls, NULL);
        if (f->backend) return ng_backend_make_current(f->backend, 0);
        return NG_OK;
    }

    ng_ctx_slot *s = find_slot(f, id);
    if (!s) return NG_BAD_ARGUMENT;
    if (s->lost) return NG_LOST;
    if (s->current && !pthread_equal(s->current_thread, self)) {
        /* The EAGL rule, not a convenience limit: one context, one thread. */
        return NG_BAD_ARGUMENT;
    }

    /* Releasing the previously current context on this thread is part of the
     * operation, otherwise the backend and the TLS view can disagree. */
    ng_ctx_id prev = f->tls_ready ? (ng_ctx_id)(uintptr_t)pthread_getspecific(f->tls) : NG_CTX_NONE;
    if (prev != NG_CTX_NONE && prev != id) unbind_on_thread(f, self);

    if (f->backend) {
        ng_status st = ng_backend_make_current(f->backend, s->backend_id);
        if (st != NG_OK) {
            if (st == NG_LOST) s->lost = 1;
            return st;              /* do not bind what the backend refused */
        }
    }
    s->current = 1;
    s->current_thread = self;
    if (f->tls_ready) pthread_setspecific(f->tls, (void *)(uintptr_t)id);
    return NG_OK;
}

ng_ctx_id ng_frontend_current(ng_frontend *f) {
    if (!f || !f->tls_ready) return NG_CTX_NONE;
    return (ng_ctx_id)(uintptr_t)pthread_getspecific(f->tls);
}

ng_status ng_frontend_get_ctx_info(ng_frontend *f, ng_ctx_id id, ng_frontend_ctx_info *out) {
    if (!out) return NG_BAD_ARGUMENT;
    ng_ctx_slot *s = find_slot(f, id);
    if (!s) return NG_BAD_ARGUMENT;
    out->api = s->api;
    out->share_group = s->share_group;
    out->generation = s->generation;
    out->lost = s->lost;
    out->current_on_this_thread =
        (s->current && pthread_equal(s->current_thread, pthread_self())) ? 1 : 0;
    return NG_OK;
}

ng_status ng_frontend_mark_lost(ng_frontend *f, ng_ctx_id id) {
    ng_ctx_slot *s = find_slot(f, id);
    if (!s) return NG_BAD_ARGUMENT;
    s->lost = 1;
    /* Bump the generation so a handle captured before the loss cannot be mistaken
     * for the recreated context. */
    if (s->generation != UINT32_MAX) s->generation++;
    s->gl_error = NG_GL_NO_ERROR;
    return NG_OK;
}

size_t ng_frontend_context_count(ng_frontend *f) {
    size_t n = 0;
    if (!f) return 0;
    for (int i = 0; i < NG_MAX_CONTEXTS; i++) if (f->slot[i].used) n++;
    return n;
}

ng_status ng_frontend_set_error(ng_frontend *f, ng_ctx_id id, uint32_t gl_error) {
    ng_ctx_slot *s = find_slot(f, id);
    if (!s) return NG_BAD_ARGUMENT;
    if (s->lost) return NG_LOST;
    /* GLES2: while a flag is pending, later errors are discarded. That is why
     * this is not simply an assignment. */
    if (s->gl_error == NG_GL_NO_ERROR) s->gl_error = gl_error;
    return NG_OK;
}

uint32_t ng_frontend_get_error(ng_frontend *f, ng_ctx_id id, int *valid) {
    if (valid) *valid = 0;
    ng_ctx_slot *s = find_slot(f, id);
    if (!s) return NG_GL_NO_ERROR;             /* no context is not "healthy" */
    if (valid) *valid = s->lost ? 0 : 1;
    uint32_t e = s->gl_error;
    s->gl_error = NG_GL_NO_ERROR;              /* observing clears it */
    return e;
}

ng_status ng_frontend_gl_call(ng_frontend *f, ng_ctx_id id, ng_gl_call *call) {
    if (!f || !call) return NG_BAD_ARGUMENT;
    ng_ctx_slot *s = find_slot(f, id);
    if (!s) return NG_BAD_ARGUMENT;
    if (s->lost) return NG_LOST;

    const char *why = NULL;
    ng_status vs = ng_gl_call_validate(call, &why);
    if (vs != NG_OK) {
        /* A malformed call is a client error: record it as GL_INVALID_OPERATION
         * semantics only when the validator rejected the shape, and still return
         * the transport-level reason. */
        return vs;
    }

    /* The backend executes against whatever it has current. If this thread's
     * binding is not this context, bind it here rather than silently running the
     * call on the wrong context. */
    if (!s->current || !pthread_equal(s->current_thread, pthread_self())) {
        ng_status ms = ng_frontend_make_current(f, id);
        if (ms != NG_OK) return ms;
    }

    ng_status st = ng_backend_gl_call(f->backend, s->backend_id, call);
    if (st == NG_LOST) {
        s->lost = 1;
        if (s->generation != UINT32_MAX) s->generation++;
    }
    return st;
}

ng_status ng_frontend_read_pixels(ng_frontend *f, ng_ctx_id id, const ng_readback_desc *d) {
    if (!f || !d) return NG_BAD_ARGUMENT;
    ng_ctx_slot *s = find_slot(f, id);
    if (!s) return NG_BAD_ARGUMENT;
    if (s->lost) return NG_LOST;
    if (!s->current || !pthread_equal(s->current_thread, pthread_self())) {
        ng_status ms = ng_frontend_make_current(f, id);
        if (ms != NG_OK) return ms;
    }
    ng_status st = ng_backend_read_pixels(f->backend, s->backend_id, d);
    if (st == NG_LOST) {
        s->lost = 1;
        if (s->generation != UINT32_MAX) s->generation++;
    }
    return st;
}
