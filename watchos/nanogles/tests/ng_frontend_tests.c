/* ng_frontend_tests.c — unit tests for the portable frontend core.
 *
 * These test LIFECYCLE RULES, not GL: registry, thread-local current context,
 * the one-context-one-thread rule, GL error ordering, generations and stale
 * handles. They run against tests/ng_fake_backend.c, which is a test double.
 *
 * Read the scope claim precisely: a pass here says "the frontend's bookkeeping
 * obeys the rules we asserted", NOT "GL works". Real GL evidence is
 * tests/ng_tests.m against Apple's actual GLES2 implementation.
 *
 * Native, no GL, no guest, no firmware.
 */
#include <pthread.h>
#include <stdio.h>
#include <string.h>

#include "ng_backend.h"
#include "ng_frontend.h"
#include "ng_ops.h"

/* test-double controls, declared by tests/ng_fake_backend.c */
ng_backend *ng_fake_create(void);
void ng_fake_destroy(ng_backend *b);
void ng_fake_fail_next(ng_backend *b, ng_status s, ng_id only_ctx);
int ng_fake_calls(ng_backend *b);
int ng_fake_current(ng_backend *b);

static int g_ran, g_failed;

static void check(int cond, const char *what) {
    printf("  %-64s %s\n", what, cond ? "OK" : "FAIL");
    g_ran++;
    if (!cond) g_failed++;
}

static ng_gl_call make_call(uint16_t op) {
    ng_gl_call c;
    memset(&c, 0, sizeof c);
    c.op = op;
    const ng_op_desc *d = ng_op_lookup(op);
    c.argc = d ? d->argc : 0;
    return c;
}

/* ---- thread helpers ---------------------------------------------------- */
typedef struct {
    ng_frontend *f;
    ng_status bind_status;
    ng_ctx_id seen_current;
    ng_ctx_id id_to_bind;
} thread_arg;

static void *bind_in_thread(void *p) {
    thread_arg *a = (thread_arg *)p;
    a->bind_status = ng_frontend_make_current(a->f, a->id_to_bind);
    a->seen_current = ng_frontend_current(a->f);
    return NULL;
}

static void *destroy_in_thread(void *p) {
    thread_arg *a = (thread_arg *)p;
    a->bind_status = ng_frontend_destroy_context(a->f, a->id_to_bind);
    return NULL;
}

int main(void) {
    printf("== NanoGLES frontend core tests (against a TEST DOUBLE, not GL) ==\n\n");
    ng_backend *b = ng_fake_create();
    ng_frontend *f = NULL;
    check(b != NULL, "test double created");
    check(ng_frontend_create(b, &f) == NG_OK && f != NULL, "frontend created");

    printf("[F01] context registry\n");
    ng_ctx_id c1 = 0, c2 = 0;
    check(ng_frontend_create_context(f, NG_API_GLES2, 0, &c1) == NG_OK && c1 != NG_CTX_NONE,
          "context 1 created with a nonzero id");
    check(ng_frontend_create_context(f, NG_API_GLES2, 0, &c2) == NG_OK && c2 != c1,
          "context 2 has a distinct id");
    check(ng_frontend_context_count(f) == 2, "two live contexts");
    ng_frontend_ctx_info info;
    check(ng_frontend_get_ctx_info(f, c1, &info) == NG_OK && info.api == NG_API_GLES2,
          "ctl info reports the API that was asked for");
    check(info.generation == 1 && info.lost == 0, "fresh context: generation 1, not lost");
    ng_ctx_id sg1 = info.share_group;
    ng_frontend_ctx_info i2;
    ng_frontend_get_ctx_info(f, c2, &i2);
    check(sg1 != i2.share_group, "two contexts created without a share group get distinct groups");
    check(ng_frontend_get_ctx_info(f, 9999, &info) == NG_BAD_ARGUMENT, "unknown id is refused");

    printf("[F02] thread-local current context\n");
    check(ng_frontend_current(f) == NG_CTX_NONE, "no context is current initially");
    check(ng_frontend_make_current(f, c1) == NG_OK, "bind c1 on this thread");
    check(ng_frontend_current(f) == c1, "current() reports c1");
    check(ng_fake_current(b) == (int)c1, "the backend was told to make c1 current");
    check(ng_frontend_make_current(f, NG_CTX_NONE) == NG_OK, "clearing the binding succeeds");
    check(ng_frontend_current(f) == NG_CTX_NONE, "nothing is current after clearing");
    check(ng_fake_current(b) == 0, "the backend binding was cleared too");

    printf("[F03] one context, one thread (the EAGL rule)\n");
    check(ng_frontend_make_current(f, c1) == NG_OK, "c1 current on the main thread");
    thread_arg ta = {f, NG_OK, 0, c1};
    pthread_t th;
    pthread_create(&th, NULL, bind_in_thread, &ta);
    pthread_join(th, NULL);
    check(ta.bind_status == NG_BAD_ARGUMENT, "a second thread cannot bind the same context");
    check(ta.seen_current == NG_CTX_NONE, "the second thread sees no current context");
    check(ng_frontend_current(f) == c1, "the main thread keeps its binding");

    printf("[F04] destroying a context another thread owns is refused\n");
    /* The main thread still owns c1 at this point. A worker must not be able to
     * pull it away, and the owning thread must still be able to. */
    {
        thread_arg td = {f, NG_OK, 0, c1};
        td.id_to_bind = c1;          /* unused by destroy_in_thread, kept explicit */
        pthread_t tdd;
        pthread_create(&tdd, NULL, destroy_in_thread, &td);
        pthread_join(tdd, NULL);
        check(td.bind_status == NG_BAD_ARGUMENT,
              "a worker thread cannot destroy a context the main thread owns");
        check(ng_frontend_context_count(f) == 2,
              "both contexts are still registered after the refused destroy");
        check(ng_frontend_destroy_context(f, c1) == NG_OK,
              "the owning thread may destroy it");
        check(ng_frontend_context_count(f) == 1, "the registry shrank to one context");
    }

    printf("[F05] stale handles do not alias a new context\n");
    ng_ctx_id c3 = 0;
    check(ng_frontend_create_context(f, NG_API_GLES2, 0, &c3) == NG_OK, "create a third context");
    check(c3 != c1, "the new context does not reuse the destroyed id");
    ng_ctx_id dead = c1;
    ng_gl_call call = make_call(NG_OP_CLEAR);
    call.arg[0] = 0x4000;
    check(ng_frontend_gl_call(f, dead, &call) == NG_BAD_ARGUMENT,
          "a call on the destroyed id is refused, not applied to the new context");

    printf("[F06] GL error state ordering\n");
    int valid = -1;
    check(ng_frontend_get_error(f, c2, &valid) == NG_GL_NO_ERROR && valid == 1,
          "a fresh context reports no error and a valid context");
    check(ng_frontend_set_error(f, c2, 0x0500) == NG_OK, "record GL_INVALID_ENUM");
    check(ng_frontend_set_error(f, c2, 0x0501) == NG_OK,
          "a second error is accepted but must be discarded, not stacked");
    uint32_t e = ng_frontend_get_error(f, c2, &valid);
    check(e == 0x0500, "glGetError returns the FIRST pending error");
    check(valid == 1, "the context is still valid while reporting an error");
    check(ng_frontend_get_error(f, c2, &valid) == NG_GL_NO_ERROR,
          "observing the error clears the flag");

    printf("[F07] no context is not the same as a healthy context\n");
    valid = -1;
    check(ng_frontend_get_error(f, 9999, &valid) == NG_GL_NO_ERROR, "unknown id reports NO_ERROR");
    check(valid == 0, "but valid==0, so a caller cannot call that healthy");

    printf("[F08] context loss and generations\n");
    ng_frontend_ctx_info before_loss;
    ng_frontend_get_ctx_info(f, c3, &before_loss);
    check(ng_frontend_mark_lost(f, c3) == NG_OK, "mark c3 lost");
    ng_frontend_ctx_info after_loss;
    ng_frontend_get_ctx_info(f, c3, &after_loss);
    check(after_loss.lost == 1, "the context reports lost");
    check(after_loss.generation == before_loss.generation + 1,
          "the generation advanced, so stale handles cannot alias it");
    ng_gl_call lost_call = make_call(NG_OP_FLUSH);
    check(ng_frontend_gl_call(f, c3, &lost_call) == NG_LOST, "a lost context refuses GL calls");

    printf("[F09] backend failure is returned, never converted to success\n");
    ng_fake_fail_next(b, NG_IO_ERROR, 0);
    ng_gl_call flaky = make_call(NG_OP_FLUSH);
    check(ng_frontend_gl_call(f, c2, &flaky) == NG_IO_ERROR,
          "the backend's NG_IO_ERROR reaches the caller unchanged");
    ng_fake_fail_next(b, NG_LOST, 0);
    check(ng_frontend_gl_call(f, c2, &flaky) == NG_LOST, "NG_LOST reaches the caller");
    check((ng_frontend_get_ctx_info(f, c2, &info), info.lost) == 1,
          "a backend NG_LOST marks the context lost so the loss is observable");

    printf("[F10] dispatch auto-binds on the calling thread\n");
    ng_ctx_id c4 = 0;
    check(ng_frontend_create_context(f, NG_API_GLES2, 0, &c4) == NG_OK, "create c4");
    check(ng_frontend_current(f) == NG_CTX_NONE || ng_frontend_current(f) == c2,
          "the calling thread is not bound to c4");
    ng_gl_call ok_call = make_call(NG_OP_FLUSH);
    int calls_before = ng_fake_calls(b);
    check(ng_frontend_gl_call(f, c4, &ok_call) == NG_OK, "a call on a non-current context works");
    check(ng_fake_calls(b) == calls_before + 1, "it really reached the backend");
    check(ng_frontend_current(f) == c4, "and the frontend bound it on this thread");

    printf("[F11] a malformed call is refused before the backend sees it\n");
    ng_gl_call bad = make_call(NG_OP_CLEAR);
    bad.argc = 0;                      /* the op takes exactly one argument */
    calls_before = ng_fake_calls(b);
    check(ng_frontend_gl_call(f, c4, &bad) == NG_BAD_ARGUMENT, "short argument list refused");
    check(ng_fake_calls(b) == calls_before, "the backend was never called");

    printf("[F12] thread exit releases the binding\n");
    /* A worker binds c4 and exits. The binding must not stay attributed to a dead
     * thread, or the main thread could never bind c4 again. */
    check(ng_frontend_make_current(f, NG_CTX_NONE) == NG_OK, "main thread clears its binding");
    thread_arg tx = {f, NG_OK, 0, c4};
    pthread_t th2;
    pthread_create(&th2, NULL, bind_in_thread, &tx);
    pthread_join(th2, NULL);
    check(tx.bind_status == NG_OK, "the worker bound c4 (main thread had released it)");
    check(ng_frontend_make_current(f, c4) == NG_OK,
          "after the worker exited the main thread may bind c4 again");
    check(ng_frontend_current(f) == c4, "and it is current here");

    printf("[F13] capacity and idempotent destroy\n");
    check(ng_frontend_destroy_context(f, 9999) == NG_OK, "destroying an unknown id is a no-op");
    int created = 0;
    ng_ctx_id extra[32];
    for (int i = 0; i < 32; i++) {
        ng_status s = ng_frontend_create_context(f, NG_API_GLES2, 0, &extra[i]);
        if (s != NG_OK) { check(s == NG_QUOTA, "capacity limit reports NG_QUOTA"); break; }
        created++;
    }
    printf("    created %d extra contexts before the quota\n", created);
    check(created < 32, "the registry is bounded rather than unbounded");

    ng_frontend_destroy(f);
    ng_fake_destroy(b);
    printf("\nRESULT: %s (%d checks, %d failed)\n", g_failed ? "FAIL" : "PASS", g_ran, g_failed);
    printf("scope: frontend bookkeeping only, against a test double. NOT a GL result.\n");
    return g_failed ? 1 : 0;
}
