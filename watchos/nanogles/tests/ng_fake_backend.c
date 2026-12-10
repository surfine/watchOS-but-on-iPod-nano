/* ng_fake_backend.c — a TEST DOUBLE, and nothing more.
 *
 * It exists so the portable frontend's lifecycle rules (registry, TLS, error
 * state, generations, stale handles) can be tested natively without GL. It does
 * NOT implement GL, it does not rasterise, and a passing test that links this
 * file is **not** evidence of GL correctness — the work order forbids counting
 * mock GL as a GL result. Real GL evidence lives in tests/ng_tests.m, which runs
 * against the genuine stack.
 *
 * It lives in tests/ on purpose: it must never be linked into a shipping build.
 */
#include <stdlib.h>
#include <string.h>

#include "ng_backend.h"

typedef struct {
    int used;
    ng_id id;
    int current_thread_id;   /* -1 = not current anywhere */
} fake_ctx;

struct ng_backend {
    fake_ctx ctx[16];
    ng_id next;
    int calls;               /* gl_call invocations that reached "execution" */
    int fail_next;           /* status to return from the next gl_call, 0 = NG_OK */
    ng_id fail_ctx;          /* only this context fails when nonzero */
    int read_pixels_calls;
};

ng_backend *ng_fake_create(void) {
    ng_backend *b = (ng_backend *)calloc(1, sizeof *b);
    if (!b) return NULL;
    b->next = 1;
    for (int i = 0; i < 16; i++) b->ctx[i].current_thread_id = -1;
    return b;
}

void ng_fake_destroy(ng_backend *b) { free(b); }
void ng_fake_fail_next(ng_backend *b, ng_status s, ng_id only_ctx) {
    b->fail_next = (int)s;
    b->fail_ctx = only_ctx;
}
int ng_fake_calls(ng_backend *b) { return b ? b->calls : -1; }
int ng_fake_current(ng_backend *b) {
    if (!b) return -1;
    for (int i = 0; i < 16; i++)
        if (b->ctx[i].used && b->ctx[i].current_thread_id != -1) return (int)b->ctx[i].id;
    return 0;
}

static fake_ctx *slot(ng_backend *b, ng_id id) {
    for (int i = 0; i < 16; i++)
        if (b->ctx[i].used && b->ctx[i].id == id) return &b->ctx[i];
    return NULL;
}

ng_status ng_backend_create_context(ng_backend *b, const ng_context_desc *d, ng_id *out) {
    if (!b || !d || !out) return NG_BAD_ARGUMENT;
    if (d->share_group != 0) return NG_UNSUPPORTED;   /* mirrors the host backend */
    for (int i = 0; i < 16; i++) {
        if (b->ctx[i].used) continue;
        b->ctx[i].used = 1;
        b->ctx[i].id = b->next++;
        b->ctx[i].current_thread_id = -1;
        *out = b->ctx[i].id;
        return NG_OK;
    }
    return NG_QUOTA;
}

ng_status ng_backend_destroy_context(ng_backend *b, ng_id id) {
    fake_ctx *c = b ? slot(b, id) : NULL;
    if (!b) return NG_BAD_ARGUMENT;
    if (!c) return NG_OK;
    c->used = 0;
    return NG_OK;
}

ng_status ng_backend_make_current(ng_backend *b, ng_id id) {
    if (!b) return NG_BAD_ARGUMENT;
    for (int i = 0; i < 16; i++)
        if (b->ctx[i].used) b->ctx[i].current_thread_id = -1;
    if (id == 0) return NG_OK;
    fake_ctx *c = slot(b, id);
    if (!c) return NG_BAD_ARGUMENT;
    c->current_thread_id = 1;
    return NG_OK;
}

ng_status ng_backend_gl_call(ng_backend *b, ng_id id, ng_gl_call *call) {
    if (!b || !call) return NG_BAD_ARGUMENT;
    if (!slot(b, id)) return NG_BAD_ARGUMENT;
    if (b->fail_next && (b->fail_ctx == 0 || b->fail_ctx == id)) {
        ng_status s = (ng_status)b->fail_next;
        b->fail_next = 0;
        return s;
    }
    b->calls++;
    call->out_written = 0;
    call->result = 0x1234;
    return NG_OK;
}

ng_status ng_backend_read_pixels(ng_backend *b, ng_id id, const ng_readback_desc *d) {
    if (!b || !d) return NG_BAD_ARGUMENT;
    if (!slot(b, id)) return NG_BAD_ARGUMENT;
    b->read_pixels_calls++;
    return NG_OK;
}

ng_status ng_backend_flush(ng_backend *b, ng_id id) { return slot(b, id) ? NG_OK : NG_BAD_ARGUMENT; }
ng_status ng_backend_finish(ng_backend *b, ng_id id) { return slot(b, id) ? NG_OK : NG_BAD_ARGUMENT; }
ng_status ng_backend_health(ng_backend *b) { return b ? NG_OK : NG_BAD_ARGUMENT; }
const char *ng_backend_name(ng_backend *b) { (void)b; return "test-double"; }
const char *ng_backend_gl_version(ng_backend *b, ng_id c) { (void)b; (void)c; return NULL; }
const char *ng_backend_gl_vendor(ng_backend *b, ng_id c) { (void)b; (void)c; return NULL; }
const char *ng_backend_gl_renderer(ng_backend *b, ng_id c) { (void)b; (void)c; return NULL; }
const char *ng_backend_glsl_version(ng_backend *b, ng_id c) { (void)b; (void)c; return NULL; }
