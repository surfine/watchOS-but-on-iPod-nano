/* ng_ops.c — op catalogue, status names and the shared call validator.
 *
 * Portable C: no GL headers, no ObjC, no host-dependency. This file is the one
 * place that decides whether a call *shape* is acceptable; the host backend and
 * the (future) software backend both trust its verdict, and the wire codec
 * performs exactly these checks before it touches a backend.
 */
#include "ng_ops.h"

#include <string.h>

/* ---- catalogue ---------------------------------------------------------- */

static const ng_op_desc g_ops[] = {
#define NG_OP_TABLE_ROW(id, name, argc, res, ...) \
    { (uint16_t)(id), name, (uint8_t)(argc), { __VA_ARGS__ }, res },
    NG_OP_LIST(NG_OP_TABLE_ROW)
#undef NG_OP_TABLE_ROW
};

size_t ng_op_count(void) { return sizeof(g_ops) / sizeof(g_ops[0]); }

const ng_op_desc *ng_op_at(size_t index) {
    if (index >= ng_op_count()) return NULL;
    return &g_ops[index];
}

const ng_op_desc *ng_op_lookup(uint16_t op) {
    /* The catalogue is a dense range starting at 1; keep this O(1) and reject
     * anything outside it instead of guessing. */
    if (op <= NG_OP_INVALID || op >= NG_OP_COUNT) return NULL;
    const ng_op_desc *d = &g_ops[op - 1];
    if (d->op != op) {
        /* Defence in depth: if the enum and the table ever disagree, say so by
         * refusing the op rather than executing the wrong one. */
        for (size_t i = 0; i < ng_op_count(); i++)
            if (g_ops[i].op == op) return &g_ops[i];
        return NULL;
    }
    return d;
}

/* ---- runtime coverage counters ------------------------------------------ */
/* Counted at the dispatch boundary, so a row in API-COVERAGE.md can say how
 * many times an op was really executed instead of "we think it works". */
static uint64_t g_hits[NG_OP_COUNT];

void ng_op_count_hit(uint16_t op) {
    if (op > NG_OP_INVALID && op < NG_OP_COUNT) g_hits[op]++;
}
uint64_t ng_op_hits(uint16_t op) {
    return (op > NG_OP_INVALID && op < NG_OP_COUNT) ? g_hits[op] : 0;
}
void ng_op_hits_reset(void) { memset(g_hits, 0, sizeof g_hits); }

const char *ng_status_name(ng_status s) {
    switch (s) {
        case NG_OK: return "NG_OK";
        case NG_BAD_ARGUMENT: return "NG_BAD_ARGUMENT";
        case NG_NO_MEMORY: return "NG_NO_MEMORY";
        case NG_UNSUPPORTED: return "NG_UNSUPPORTED";
        case NG_IO_ERROR: return "NG_IO_ERROR";
        case NG_LOST: return "NG_LOST";
        case NG_TIMEOUT: return "NG_TIMEOUT";
        case NG_PROTOCOL: return "NG_PROTOCOL";
        case NG_QUOTA: return "NG_QUOTA";
        default: return "NG_STATUS_UNKNOWN";
    }
}

/* ---- validation --------------------------------------------------------- */

/* Count BLOB_IN / STRING slots and the blob bytes they require. Returns
 * NG_OK even when the total is 0. */
static ng_status blob_requirement(const ng_gl_call *call, const ng_op_desc *d,
                                  size_t *need, const char **why) {
    size_t total = 0;
    int have_string = 0, have_blob = 0;

    if ((call->flags & NG_CALL_FLAG_CLIENT_ARRAY) &&
        (call->flags & NG_CALL_FLAG_BUFFER_OFFSET)) {
        *why = "CLIENT_ARRAY and BUFFER_OFFSET are mutually exclusive";
        return NG_BAD_ARGUMENT;
    }
    /* The index/attribute argument of these two ops has a dual meaning; when the
     * caller says it is a byte offset into a bound buffer it is a plain integer
     * and carries no bytes. */
    const int offset_form =
        (call->flags & NG_CALL_FLAG_BUFFER_OFFSET) &&
        (call->op == NG_OP_VERTEX_ATTRIB_POINTER || call->op == NG_OP_DRAW_ELEMENTS);

    for (uint8_t i = 0; i < d->argc; i++) {
        switch (d->argt[i]) {
            case NG_A_BLOB_IN: {
                if (offset_form) break;
                have_blob = 1;
                const uint64_t len = call->arg[i];
                /* A guest-supplied length is untrusted: reject before adding so
                 * the sum cannot wrap. */
                if (len > (uint64_t)SIZE_MAX || total > SIZE_MAX - (size_t)len) {
                    *why = "blob length overflows size_t when summed";
                    return NG_BAD_ARGUMENT;
                }
                total += (size_t)len;
                break;
            }
            case NG_A_STRING: {
                have_string = 1;
                const uint64_t len = call->arg[i];
                if (len == 0) { *why = "GLchar* name has zero length (no NUL)"; return NG_BAD_ARGUMENT; }
                if (len > (uint64_t)SIZE_MAX || total > SIZE_MAX - (size_t)len) {
                    *why = "string length overflows size_t when summed";
                    return NG_BAD_ARGUMENT;
                }
                total += (size_t)len;
                break;
            }
            default: break;
        }
    }
    if (have_string && have_blob) {
        *why = "op combines a GLchar* name with a bulk blob; unsupported by this codec";
        return NG_BAD_ARGUMENT;
    }
    *need = total;
    return NG_OK;
}

ng_status ng_gl_call_validate(const ng_gl_call *call, const char **why) {
    static const char *dummy = "";
    if (!why) why = &dummy;
    *why = "";

    if (!call) { *why = "null call"; return NG_BAD_ARGUMENT; }
    const ng_op_desc *d = ng_op_lookup(call->op);
    if (!d) { *why = "unknown op"; return NG_UNSUPPORTED; }
    if (call->argc != d->argc) { *why = "argc does not match the op's schema"; return NG_BAD_ARGUMENT; }

    for (uint8_t i = 0; i < d->argc; i++) {
        const ng_argtype t = d->argt[i];
        if (t == NG_A_BOOL && call->arg[i] > 1) {
            *why = "boolean argument is not 0 or 1";
            return NG_BAD_ARGUMENT;
        }
    }

    size_t need = 0;
    ng_status s = blob_requirement(call, d, &need, why);
    if (s != NG_OK) return s;

    if (need > 0) {
        if (!call->blob) { *why = "op needs blob bytes but blob is NULL"; return NG_BAD_ARGUMENT; }
        if (call->blob_len < need) {
            *why = "blob is shorter than the declared argument lengths";
            return NG_BAD_ARGUMENT;
        }
    } else if (call->blob_len != 0 && !call->blob) {
        *why = "blob_len is nonzero but blob is NULL";
        return NG_BAD_ARGUMENT;
    }

    /* A GLchar* name must be exactly one NUL-terminated string: the declared
     * length includes the terminator, and no NUL may appear earlier. This is
     * what keeps a name from being silently truncated on the wire. */
    for (uint8_t i = 0; i < d->argc; i++) {
        if (d->argt[i] != NG_A_STRING) continue;
        const size_t len = (size_t)call->arg[i];
        const unsigned char *b = (const unsigned char *)call->blob;
        if (b[len - 1] != 0) { *why = "GLchar* name is not NUL-terminated at its declared length"; return NG_BAD_ARGUMENT; }
        for (size_t k = 0; k + 1 < len; k++) {
            if (b[k] == 0) { *why = "GLchar* name contains an embedded NUL"; return NG_BAD_ARGUMENT; }
        }
    }

    if (d->result == NG_R_BYTES) {
        if (!call->out) { *why = "op writes bytes but out is NULL"; return NG_BAD_ARGUMENT; }
        if (call->out_cap == 0) { *why = "op writes bytes but out_cap is 0"; return NG_BAD_ARGUMENT; }
    }
    return NG_OK;
}
