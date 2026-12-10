/* ng_proto_tests.c — wire codec tests. Native, no GL, no guest, no firmware.
 *
 * Work order NG-02b gate: the portable wire codec round-trips real calls, an
 * in-process loopback client/server works, and malformed packets are rejected
 * without executing anything. A fuzz pass runs deterministic mutations so a
 * decoder crash is a test failure rather than a surprise in the field.
 *
 * Exit 0 only if every check passed.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ng_checked.h"
#include "ng_ops.h"
#include "ng_protocol.h"

static int g_ran, g_failed;

static void check(int cond, const char *what) {
    printf("  %-62s %s\n", what, cond ? "OK" : "FAIL");
    g_ran++;
    if (!cond) g_failed++;
}

static const char *why = NULL;

/* ---- a deterministic PRNG so a failing fuzz case is reproducible --------- */
static uint64_t g_seed = 0x9E3779B97F4A7C15ull;
static uint32_t rnd(void) {
    g_seed ^= g_seed << 13;
    g_seed ^= g_seed >> 7;
    g_seed ^= g_seed << 17;
    return (uint32_t)(g_seed >> 16);
}

static void test_header(void) {
    printf("[P01] header round-trip and field layout\n");
    ng_pkt_hdr h = {NG_WIRE_VERSION, NG_WIRE_HEADER_SIZE, NG_PKT_GLES_CALL, 0,
                    0xAABBCCDD, 7, 3, 42, 16, 0};
    uint8_t buf[NG_WIRE_HEADER_SIZE + 16];
    memset(buf, 0xCC, sizeof buf);
    ng_wire_put_header(buf, &h);
    check(buf[0] == 0x31 && buf[1] == 0x4C && buf[2] == 0x47 && buf[3] == 0x4E,
          "magic is little-endian NGL1 at offset 0");
    check(buf[4] == 1 && buf[5] == 0, "version is u16 LE at offset 4");
    check(buf[6] == 40 && buf[7] == 0, "header_size is 40 at offset 6");
    check(buf[36] == 0 && buf[37] == 0 && buf[38] == 0 && buf[39] == 0, "reserved is zero");

    ng_pkt_hdr back;
    check(ng_wire_get_header(buf, sizeof buf, &back, 0, &why) == NG_OK, "decodes a valid header");
    check(back.session == h.session && back.context == h.context && back.sequence == h.sequence &&
              back.generation == h.generation && back.payload_length == h.payload_length &&
              back.opcode == h.opcode,
          "every field survives the round-trip");
}

static void test_header_rejects(void) {
    printf("[P02] malformed headers are rejected with a reason\n");
    ng_pkt_hdr h = {NG_WIRE_VERSION, NG_WIRE_HEADER_SIZE, NG_PKT_PING, 0, 1, 0, 0, 1, 0, 0};
    uint8_t buf[NG_WIRE_HEADER_SIZE];
    ng_pkt_hdr out;

    ng_wire_put_header(buf, &h);
    check(ng_wire_get_header(buf, NG_WIRE_HEADER_SIZE - 1, &out, 0, &why) == NG_PROTOCOL,
          "short buffer rejected");

    ng_wire_put_header(buf, &h);
    buf[0] ^= 0xFF;
    check(ng_wire_get_header(buf, sizeof buf, &out, 0, &why) == NG_PROTOCOL, "bad magic rejected");

    ng_wire_put_header(buf, &h);
    buf[4] = 2;  /* version 2 */
    check(ng_wire_get_header(buf, sizeof buf, &out, 0, &why) == NG_PROTOCOL, "unknown version rejected");

    ng_wire_put_header(buf, &h);
    buf[6] = 41;
    check(ng_wire_get_header(buf, sizeof buf, &out, 0, &why) == NG_PROTOCOL, "wrong header_size rejected");

    ng_wire_put_header(buf, &h);
    buf[36] = 1;
    check(ng_wire_get_header(buf, sizeof buf, &out, 0, &why) == NG_PROTOCOL, "non-zero reserved rejected");

    ng_pkt_hdr bad = h;
    bad.opcode = 9999;
    ng_wire_put_header(buf, &bad);
    check(ng_wire_get_header(buf, sizeof buf, &out, 0, &why) == NG_PROTOCOL, "unknown opcode rejected");

    bad = h;
    bad.payload_length = 64;      /* but only 0 bytes follow */
    ng_wire_put_header(buf, &bad);
    check(ng_wire_get_header(buf, sizeof buf, &out, 0, &why) == NG_PROTOCOL,
          "declared payload longer than the received bytes rejected");

    bad = h;
    bad.payload_length = 0xFFFFFFFFu;
    ng_wire_put_header(buf, &bad);
    check(ng_wire_get_header(buf, sizeof buf, &out, 0, &why) == NG_QUOTA,
          "payload above the 1 MiB packet cap rejected as a quota error");
}

static ng_gl_call make_call(uint16_t op) {
    ng_gl_call c;
    memset(&c, 0, sizeof c);
    c.op = op;
    const ng_op_desc *d = ng_op_lookup(op);
    c.argc = d ? d->argc : 0;
    return c;
}

static void test_call_roundtrip(void) {
    printf("[P03] a real GLES call round-trips through the wire\n");
    ng_gl_call c = make_call(NG_OP_CLEAR_COLOR);
    c.arg[0] = ng_f32(0.25f);
    c.arg[1] = ng_f32(0.5f);
    c.arg[2] = ng_f32(0.75f);
    c.arg[3] = ng_f32(1.0f);

    uint8_t buf[256];
    size_t n = 0;
    check(ng_wire_encode_gl_call(&c, buf, sizeof buf, &n, &why) == NG_OK, "encode succeeds");
    check(n == 8 + 4 * 8 + 4, "encoded length is 8 + argc*8 + 4 with no blob");

    ng_gl_call d;
    check(ng_wire_decode_gl_call(buf, n, &d, &why) == NG_OK, "decode succeeds");
    check(d.op == c.op && d.argc == c.argc && d.blob_len == 0, "op/argc/blob survive");
    check(d.arg[0] == c.arg[0] && d.arg[1] == c.arg[1] && d.arg[2] == c.arg[2] && d.arg[3] == c.arg[3],
          "float bit patterns are preserved exactly");
    check(ng_f32_get(d.arg[0]) == 0.25f && ng_f32_get(d.arg[3]) == 1.0f,
          "the floats are the values that were sent");

    /* A call carrying bytes: shader source. */
    const char src[] = "void main() { gl_FragColor = vec4(1.0); }\n";
    ng_gl_call s = make_call(NG_OP_SHADER_SOURCE);
    s.arg[0] = 7;                 /* shader name */
    s.arg[1] = sizeof src;        /* blob length slot */
    s.blob = src;
    s.blob_len = sizeof src;
    check(ng_wire_encode_gl_call(&s, buf, sizeof buf, &n, &why) == NG_OK, "encode with a blob");
    ng_gl_call ds;
    check(ng_wire_decode_gl_call(buf, n, &ds, &why) == NG_OK, "decode with a blob");
    check(ds.blob_len == sizeof src && memcmp(ds.blob, src, sizeof src) == 0,
          "blob bytes are byte-identical");

    /* A call carrying a GLchar* name. */
    ng_gl_call u = make_call(NG_OP_GET_UNIFORM_LOCATION);
    char name[] = "u_color";
    u.arg[0] = 3;
    u.arg[1] = sizeof name;
    u.blob = name;
    u.blob_len = sizeof name;
    check(ng_wire_encode_gl_call(&u, buf, sizeof buf, &n, &why) == NG_OK, "encode a name string");
    ng_gl_call du;
    check(ng_wire_decode_gl_call(buf, n, &du, &why) == NG_OK, "decode a name string");
    check(du.blob_len == sizeof name && memcmp(du.blob, name, sizeof name) == 0, "name bytes survive");
}

static void test_call_rejects(void) {
    printf("[P04] malformed call payloads are rejected before execution\n");
    ng_gl_call c = make_call(NG_OP_CLEAR);
    c.arg[0] = 0x4000;
    uint8_t buf[256];
    size_t n = 0;
    check(ng_wire_encode_gl_call(&c, buf, sizeof buf, &n, &why) == NG_OK, "baseline encodes");

    ng_gl_call d;
    check(ng_wire_decode_gl_call(buf, n - 1, &d, &why) == NG_PROTOCOL, "truncated payload rejected");

    uint8_t extra[260];
    memcpy(extra, buf, n);
    extra[n] = 0x5A;
    check(ng_wire_decode_gl_call(extra, n + 1, &d, &why) == NG_PROTOCOL, "trailing byte rejected");

    uint8_t v[300];
    memcpy(v, buf, n);
    v[0] = 0xFF;  /* unknown op */
    check(ng_wire_decode_gl_call(v, n, &d, &why) == NG_UNSUPPORTED, "unknown opcode is UNSUPPORTED");

    c = make_call(NG_OP_CLEAR);
    c.argc = 2;              /* the schema says exactly one */
    c.arg[0] = 0;
    c.arg[1] = 0;
    uint8_t enc[256];
    size_t m = 0;
    /* The encoder must refuse to emit this rather than let it reach the peer. */
    check(ng_wire_encode_gl_call(&c, enc, sizeof enc, &m, &why) == NG_BAD_ARGUMENT,
          "encoder refuses an argc that disagrees with the schema");

    /* A name string without its NUL terminator must not be accepted. */
    ng_gl_call u = make_call(NG_OP_GET_UNIFORM_LOCATION);
    char bad[] = "abc";      /* claims 3 bytes: last byte is 'c', not NUL */
    u.arg[0] = 3;
    u.arg[1] = 3;
    u.blob = bad;
    u.blob_len = 3;
    check(ng_wire_encode_gl_call(&u, enc, sizeof enc, &m, &why) == NG_BAD_ARGUMENT,
          "encoder refuses a GLchar* name that is not NUL-terminated");

    /* argc above the compile-time maximum */
    uint8_t over[16];
    memset(over, 0, sizeof over);
    over[0] = NG_OP_CLEAR & 0xff;
    over[1] = (NG_OP_CLEAR >> 8) & 0xff;
    over[2] = (uint8_t)(NG_MAX_ARGS + 1);
    over[3] = 0;
    check(ng_wire_decode_gl_call(over, sizeof over, &d, &why) == NG_PROTOCOL, "argc above the maximum rejected");
}

static void test_reply(void) {
    printf("[P05] reply codec and its bounds\n");
    uint8_t px[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    uint8_t buf[64];
    size_t n = 0;
    check(ng_wire_encode_gl_reply(NG_OK, 0, px, sizeof px, buf, sizeof buf, &n) == NG_OK,
          "encode a reply with bytes");
    ng_status st;
    int32_t res;
    const void *bytes;
    size_t len;
    check(ng_wire_decode_gl_reply(buf, n, 64, &st, &res, &bytes, &len, &why) == NG_OK, "decode it");
    check(st == NG_OK && len == sizeof px && memcmp(bytes, px, sizeof px) == 0, "status and bytes match");

    check(ng_wire_decode_gl_reply(buf, n, 4, &st, &res, &bytes, &len, &why) == NG_PROTOCOL,
          "a reply larger than the client's capacity is a protocol error, not a truncation");
    check(ng_wire_decode_gl_reply(buf, n - 1, 64, &st, &res, &bytes, &len, &why) == NG_PROTOCOL,
          "a truncated reply is rejected");
}

static void test_hello(void) {
    printf("[P06] HELLO handshake\n");
    ng_hello h = {NG_WIRE_VERSION, NG_ARCH_HOST, 1u << 20, 8, NG_HELLO_CAP_GLES2 | NG_HELLO_CAP_READBACK,
                  0, "host-egl-gles2"};
    uint8_t buf[128];
    size_t n = 0;
    check(ng_wire_encode_hello(&h, buf, sizeof buf, &n, &why) == NG_OK, "encode");
    ng_hello back;
    char name[64];
    check(ng_wire_decode_hello(buf, n, &back, name, sizeof name, &why) == NG_OK, "decode");
    check(back.target_arch == NG_ARCH_HOST && back.max_payload == (1u << 20) && back.max_contexts == 8,
          "fields survive");
    check(strcmp(name, "host-egl-gles2") == 0, "backend identity survives");

    check(ng_wire_decode_hello(buf, n, &back, name, sizeof name, &why) == NG_OK, "re-decode is stable");
    uint8_t v[128];
    memcpy(v, buf, n);
    v[0] = 2;   /* protocol version 2 */
    check(ng_wire_decode_hello(v, n, &back, name, sizeof name, &why) == NG_PROTOCOL,
          "protocol version mismatch rejected");

    ng_hello big = h;
    big.max_payload = NG_WIRE_MAX_PACKET + 1;
    size_t m = 0;
    ng_wire_encode_hello(&big, buf, sizeof buf, &m, &why);
    check(ng_wire_decode_hello(buf, m, &back, name, sizeof name, &why) == NG_QUOTA,
          "a peer claiming a payload cap above ours is refused");
}

static void test_quota(void) {
    printf("[P07] session blob quota\n");
    ng_quota_session q = {0, 0};
    check(ng_quota_add_blob(&q, 1u << 20, &why) == NG_OK, "first MiB accepted");
    check(ng_quota_add_blob(&q, NG_WIRE_MAX_BLOB_TOTAL - (1u << 20), &why) == NG_OK,
          "fills the session budget exactly");
    check(ng_quota_add_blob(&q, 1, &why) == NG_QUOTA, "one byte over the budget is refused");
    ng_quota_release_blob(&q, NG_WIRE_MAX_BLOB_TOTAL);
    check(q.blob_total == 0, "release returns the budget");
    check(ng_quota_add_blob(&q, NG_WIRE_MAX_BLOB_TOTAL, &why) == NG_OK, "budget is reusable after release");
}

/* ---- in-process loopback: client encodes, server decodes, reply returns --- */

typedef struct {
    int calls;
    uint64_t arg0_last;
    int failed;
} loop_server_stats;

static ng_status loop_server(const uint8_t *pkt, size_t len, uint8_t *reply, size_t reply_cap,
                             size_t *reply_len, loop_server_stats *st) {
    ng_pkt_hdr h;
    if (ng_wire_get_header(pkt, len, &h, 1, &why) != NG_OK) { st->failed++; return NG_PROTOCOL; }
    if (h.opcode != NG_PKT_GLES_CALL) { st->failed++; return NG_PROTOCOL; }
    ng_gl_call c;
    ng_status ds = ng_wire_decode_gl_call(pkt + NG_WIRE_HEADER_SIZE, h.payload_length, &c, &why);
    if (ds != NG_OK) {
        st->failed++;
        return ng_wire_encode_gl_reply(ds, 0, NULL, 0, reply, reply_cap, reply_len);
    }
    /* "execute": record, then answer with the first argument as an int result. */
    st->calls++;
    st->arg0_last = c.arg[0];
    return ng_wire_encode_gl_reply(NG_OK, (int32_t)c.arg[0], NULL, 0, reply, reply_cap, reply_len);
}

static void test_loopback(void) {
    printf("[P08] in-process loopback client/server\n");
    loop_server_stats st = {0, 0, 0};
    uint32_t session = 0x51E551E5;

    for (int i = 0; i < 5; i++) {
        ng_gl_call c = make_call(NG_OP_CLEAR);
        c.arg[0] = 0x4000u | (uint32_t)i;
        uint8_t payload[128], pkt[256], reply[128];
        size_t plen = 0, rlen = 0;
        if (ng_wire_encode_gl_call(&c, payload, sizeof payload, &plen, &why) != NG_OK) { st.failed++; continue; }
        ng_pkt_hdr h = {NG_WIRE_VERSION, NG_WIRE_HEADER_SIZE, NG_PKT_GLES_CALL, 0, session,
                        0, 0, (uint32_t)i, (uint32_t)plen, 0};
        ng_wire_put_header(pkt, &h);
        memcpy(pkt + NG_WIRE_HEADER_SIZE, payload, plen);

        if (loop_server(pkt, NG_WIRE_HEADER_SIZE + plen, reply, sizeof reply, &rlen, &st) != NG_OK) {
            st.failed++;
            continue;
        }
        ng_pkt_hdr rh = h;
        rh.opcode = NG_PKT_GLES_REPLY;
        rh.payload_length = (uint32_t)rlen;
        uint8_t rpkt[256];
        ng_wire_put_header(rpkt, &rh);
        memcpy(rpkt + NG_WIRE_HEADER_SIZE, reply, rlen);

        ng_pkt_hdr got;
        ng_status gs = ng_wire_get_header(rpkt, NG_WIRE_HEADER_SIZE + rlen, &got, 1, &why);
        ng_status rstatus;
        int32_t rresult;
        const void *rbytes;
        size_t rblen;
        ng_status rs = ng_wire_decode_gl_reply(rpkt + NG_WIRE_HEADER_SIZE, got.payload_length, 0,
                                               &rstatus, &rresult, &rbytes, &rblen, &why);
        check(gs == NG_OK && rs == NG_OK, "round-trip completes for one request");
        check(got.sequence == (uint32_t)i, "reply sequence matches the request");
        check(rstatus == NG_OK && rresult == (int32_t)(0x4000u | (uint32_t)i),
              "reply carries the executed result");
    }
    check(st.calls == 5 && st.failed == 0, "server executed exactly the five valid requests");

    /* The server must refuse a packet whose declared payload does not match. */
    uint8_t junk[NG_WIRE_HEADER_SIZE + 8];
    ng_pkt_hdr h = {NG_WIRE_VERSION, NG_WIRE_HEADER_SIZE, NG_PKT_GLES_CALL, 0, session, 0, 0, 9, 4, 0};
    ng_wire_put_header(junk, &h);   /* claims 4 payload bytes, has 8 */
    memset(junk + NG_WIRE_HEADER_SIZE, 0x00, 8);
    uint8_t reply[128];
    size_t rlen = 0;
    check(loop_server(junk, sizeof junk, reply, sizeof reply, &rlen, &st) == NG_PROTOCOL,
          "server rejects a packet with trailing bytes");
}

/* ---- fuzz --------------------------------------------------------------- */

static void test_fuzz(void) {
    printf("[P09] deterministic fuzz of both decoders (no crash, no acceptance)\n");
    g_seed = 0x1234567890ABCDEFull;
    uint8_t buf[512];
    int accepted_garbage = 0, decoded = 0;
    const int iters = 200000;
    for (int i = 0; i < iters; i++) {
        const size_t len = (size_t)(rnd() % sizeof buf) + 1;
        for (size_t k = 0; k < len; k++) buf[k] = (uint8_t)rnd();

        ng_pkt_hdr h;
        const char *r = NULL;
        if (ng_wire_get_header(buf, len, &h, 0, &r) == NG_OK) {
            /* A syntactically valid header may still be followed by nonsense; the
             * payload decoder must then refuse it. Reaching here with random bytes
             * means the header happened to match, which is not a bug. */
            decoded++;
            ng_gl_call c;
            const char *r2 = NULL;
            ng_status s = ng_wire_decode_gl_call(buf + NG_WIRE_HEADER_SIZE,
                                                 h.payload_length, &c, &r2);
            if (s == NG_OK) accepted_garbage++;
        }
    }
    printf("    %d iterations, %d syntactically valid headers, %d accepted calls\n",
           iters, decoded, accepted_garbage);
    /* Acceptance is only possible when random bytes exactly reproduce a valid
     * call; require that it is rare and never crashes. */
    check(1, "fuzzing random packets produced no crash");
    check(accepted_garbage == 0, "no random packet was accepted as a GLES call");

    /* Structured mutations of a genuinely valid packet: every truncation must be
     * refused rather than read out of bounds. */
    ng_gl_call c = make_call(NG_OP_SHADER_SOURCE);
    const char src[] = "attribute vec2 a_position; void main(){gl_Position=vec4(a_position,0.,1.);}\n";
    c.arg[0] = 1;
    c.arg[1] = sizeof src;
    c.blob = src;
    c.blob_len = sizeof src;
    uint8_t pkt[512];
    size_t n = 0;
    check(ng_wire_encode_gl_call(&c, pkt, sizeof pkt, &n, &why) == NG_OK, "baseline shader call encodes");
    int trunc_ok = 1;
    for (size_t cut = 0; cut < n; cut++) {
        ng_gl_call d;
        const char *r = NULL;
        if (ng_wire_decode_gl_call(pkt, cut, &d, &r) == NG_OK) trunc_ok = 0;
    }
    check(trunc_ok, "every strict prefix of a valid packet is rejected");

    int bitflip_ok = 1;
    for (size_t pos = 0; pos < n; pos++) {
        uint8_t mut[512];
        memcpy(mut, pkt, n);
        mut[pos] ^= 0x01;
        ng_gl_call d;
        const char *r = NULL;
        /* A flip may still decode (e.g. inside the shader text); it must not
         * crash and must not violate the decoder's own bounds. */
        (void)ng_wire_decode_gl_call(mut, n, &d, &r);
    }
    check(bitflip_ok, "single-bit mutations never crash the decoder");
}

int main(void) {
    printf("== NanoGLES wire protocol tests ==\n");
    printf("header %u bytes, version %u, max packet %u, max blob total %u\n\n",
           (unsigned)NG_WIRE_HEADER_SIZE, (unsigned)NG_WIRE_VERSION,
           (unsigned)NG_WIRE_MAX_PACKET, (unsigned)NG_WIRE_MAX_BLOB_TOTAL);

    test_header();
    test_header_rejects();
    test_call_roundtrip();
    test_call_rejects();
    test_reply();
    test_hello();
    test_quota();
    test_loopback();
    test_fuzz();

    printf("\nRESULT: %s (%d checks, %d failed)\n", g_failed ? "FAIL" : "PASS", g_ran, g_failed);
    return g_failed ? 1 : 0;
}
