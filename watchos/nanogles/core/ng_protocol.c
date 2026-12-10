/* ng_protocol.c — wire codec. Portable C, no GL, no ObjC, no host dependency.
 *
 * Every read is bounds-checked against the byte count actually received. Nothing
 * here trusts a length because it arrived in a packet: a length is a claim, and
 * a claim is only usable after it has been compared with reality.
 */
#include "ng_protocol.h"

#include <string.h>

/* ---- little-endian primitives ------------------------------------------ */

static void put_u16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xff);
    p[1] = (uint8_t)((v >> 8) & 0xff);
}
static void put_u32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xff);
    p[1] = (uint8_t)((v >> 8) & 0xff);
    p[2] = (uint8_t)((v >> 16) & 0xff);
    p[3] = (uint8_t)((v >> 24) & 0xff);
}
static void put_u64(uint8_t *p, uint64_t v) {
    put_u32(p, (uint32_t)(v & 0xffffffffu));
    put_u32(p + 4, (uint32_t)(v >> 32));
}
static uint16_t get_u16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}
static uint32_t get_u32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}
static uint64_t get_u64(const uint8_t *p) {
    return (uint64_t)get_u32(p) | ((uint64_t)get_u32(p + 4) << 32);
}

/* ---- header ------------------------------------------------------------ */

void ng_wire_put_header(uint8_t out[NG_WIRE_HEADER_SIZE], const ng_pkt_hdr *h) {
    put_u32(out + 0, NG_WIRE_MAGIC);
    put_u16(out + 4, h->version);
    put_u16(out + 6, h->header_size);
    put_u32(out + 8, h->opcode);
    put_u32(out + 12, h->status);
    put_u32(out + 16, h->session);
    put_u32(out + 20, h->context);
    put_u32(out + 24, h->generation);
    put_u32(out + 28, h->sequence);
    put_u32(out + 32, h->payload_length);
    put_u32(out + 36, h->reserved);
}

ng_status ng_wire_get_header(const uint8_t *in, size_t len, ng_pkt_hdr *out, int exact,
                             const char **why) {
    static const char *dummy = "";
    if (!why) why = &dummy;
    *why = "";
    if (!in || !out) { *why = "null buffer"; return NG_BAD_ARGUMENT; }
    if (len < NG_WIRE_HEADER_SIZE) { *why = "shorter than the wire header"; return NG_PROTOCOL; }
    if (get_u32(in + 0) != NG_WIRE_MAGIC) { *why = "bad magic"; return NG_PROTOCOL; }

    out->version = get_u16(in + 4);
    out->header_size = get_u16(in + 6);
    out->opcode = get_u32(in + 8);
    out->status = get_u32(in + 12);
    out->session = get_u32(in + 16);
    out->context = get_u32(in + 20);
    out->generation = get_u32(in + 24);
    out->sequence = get_u32(in + 28);
    out->payload_length = get_u32(in + 32);
    out->reserved = get_u32(in + 36);

    if (out->version != NG_WIRE_VERSION) { *why = "unsupported protocol version"; return NG_PROTOCOL; }
    if (out->header_size != NG_WIRE_HEADER_SIZE) { *why = "unsupported header size"; return NG_PROTOCOL; }
    if (out->reserved != 0) { *why = "reserved header word is not zero"; return NG_PROTOCOL; }
    if (out->opcode == NG_PKT_INVALID || out->opcode >= NG_PKT_OP_COUNT) {
        *why = "unknown opcode";
        return NG_PROTOCOL;
    }
    if (out->payload_length > NG_WIRE_MAX_PACKET) { *why = "payload exceeds the packet cap"; return NG_QUOTA; }

    /* The declared length must be satisfiable by the bytes we actually have. */
    const size_t available = len - NG_WIRE_HEADER_SIZE;
    if (out->payload_length > available) {
        *why = "declared payload length exceeds the received bytes";
        return NG_PROTOCOL;
    }
    if (exact && out->payload_length != available) {
        *why = "trailing bytes after the declared payload";
        return NG_PROTOCOL;
    }
    return NG_OK;
}

/* ---- GLES call payload ------------------------------------------------- */

ng_status ng_wire_encode_gl_call(const ng_gl_call *call, uint8_t *buf, size_t cap,
                                 size_t *written, const char **why) {
    static const char *dummy = "";
    if (!why) why = &dummy;
    *why = "";
    if (!call || !buf || !written) { *why = "null argument"; return NG_BAD_ARGUMENT; }

    /* Refuse to emit something the peer would have to reject: encoding and
     * validating must agree, or the two sides drift. */
    ng_status vs = ng_gl_call_validate(call, why);
    if (vs != NG_OK) return vs;

    const size_t need = 8u + (size_t)call->argc * 8u + 4u + call->blob_len;
    if (need > cap) { *why = "encode buffer too small"; return NG_QUOTA; }
    if (need > NG_WIRE_MAX_PACKET) { *why = "encoded call exceeds the packet cap"; return NG_QUOTA; }

    size_t o = 0;
    put_u16(buf + o, call->op); o += 2;
    put_u16(buf + o, call->argc); o += 2;
    put_u32(buf + o, call->flags); o += 4;
    for (uint8_t i = 0; i < call->argc; i++) { put_u64(buf + o, call->arg[i]); o += 8; }
    put_u32(buf + o, (uint32_t)call->blob_len); o += 4;
    if (call->blob_len) { memcpy(buf + o, call->blob, call->blob_len); o += call->blob_len; }

    *written = o;
    return NG_OK;
}

ng_status ng_wire_decode_gl_call(const uint8_t *payload, size_t len, ng_gl_call *call,
                                 const char **why) {
    static const char *dummy = "";
    if (!why) why = &dummy;
    *why = "";
    if (!payload || !call) { *why = "null argument"; return NG_BAD_ARGUMENT; }
    if (len < 8) { *why = "payload shorter than the fixed prefix"; return NG_PROTOCOL; }

    memset(call, 0, sizeof *call);
    call->op = get_u16(payload + 0);
    call->argc = (uint8_t)(get_u16(payload + 2) & 0xff);
    call->flags = (uint8_t)(get_u32(payload + 4) & 0xff);

    if (call->argc > NG_WIRE_MAX_ARGS) { *why = "argc exceeds the maximum"; return NG_PROTOCOL; }

    /* argc-sized block must fit before reading it. */
    const size_t args_bytes = (size_t)call->argc * 8u;
    if (len < 8u + args_bytes + 4u) { *why = "payload shorter than argc args + blob length"; return NG_PROTOCOL; }

    const ng_op_desc *d = ng_op_lookup(call->op);
    if (!d) { *why = "unknown opcode in GLES_CALL"; return NG_UNSUPPORTED; }
    if (call->argc != d->argc) { *why = "argc disagrees with the op schema"; return NG_PROTOCOL; }

    size_t o = 8;
    for (uint8_t i = 0; i < call->argc; i++) { call->arg[i] = get_u64(payload + o); o += 8; }
    const uint32_t blob_len = get_u32(payload + o); o += 4;

    if (blob_len > NG_WIRE_MAX_PACKET) { *why = "blob length exceeds the packet cap"; return NG_QUOTA; }
    if (blob_len > len - o) { *why = "blob length exceeds the remaining payload"; return NG_PROTOCOL; }
    if (blob_len != len - o) { *why = "trailing bytes after the declared blob"; return NG_PROTOCOL; }

    call->blob = blob_len ? (const void *)(payload + o) : NULL;
    call->blob_len = blob_len;

    /* The same validator the in-process path uses: one definition of "valid". */
    return ng_gl_call_validate(call, why);
}

/* ---- GLES reply payload ------------------------------------------------- */

ng_status ng_wire_encode_gl_reply(ng_status status, int32_t result, const void *bytes,
                                  size_t bytes_len, uint8_t *buf, size_t cap, size_t *written) {
    if (!buf || !written) return NG_BAD_ARGUMENT;
    if (bytes_len && !bytes) return NG_BAD_ARGUMENT;
    const size_t need = 12u + bytes_len;
    if (need > cap) return NG_QUOTA;
    put_u32(buf + 0, (uint32_t)status);
    put_u32(buf + 4, (uint32_t)result);
    put_u32(buf + 8, (uint32_t)bytes_len);
    if (bytes_len) memcpy(buf + 12, bytes, bytes_len);
    *written = need;
    return NG_OK;
}

ng_status ng_wire_decode_gl_reply(const uint8_t *payload, size_t len, size_t out_cap,
                                  ng_status *status, int32_t *result, const void **bytes,
                                  size_t *bytes_len, const char **why) {
    static const char *dummy = "";
    if (!why) why = &dummy;
    *why = "";
    if (!payload || !status || !result || !bytes || !bytes_len) { *why = "null argument"; return NG_BAD_ARGUMENT; }
    if (len < 12) { *why = "reply shorter than its fixed prefix"; return NG_PROTOCOL; }

    const uint32_t st = get_u32(payload + 0);
    if (st > (uint32_t)NG_QUOTA) { *why = "reply status is not a known ng_status"; return NG_PROTOCOL; }
    *status = (ng_status)st;
    *result = (int32_t)get_u32(payload + 4);

    const uint32_t n = get_u32(payload + 8);
    if (n > len - 12) { *why = "reply byte count exceeds the payload"; return NG_PROTOCOL; }
    if (n != len - 12) { *why = "trailing bytes after the reply"; return NG_PROTOCOL; }
    /* The host may not answer with more than the client said it could receive;
     * a longer answer is a protocol violation, not something to truncate. */
    if (n > out_cap) { *why = "reply exceeds the client's output capacity"; return NG_PROTOCOL; }

    *bytes = n ? (const void *)(payload + 12) : NULL;
    *bytes_len = n;
    return NG_OK;
}

/* ---- HELLO -------------------------------------------------------------- */

ng_status ng_wire_encode_hello(const ng_hello *h, uint8_t *buf, size_t cap, size_t *written,
                               const char **why) {
    static const char *dummy = "";
    if (!why) why = &dummy;
    *why = "";
    if (!h || !buf || !written) { *why = "null argument"; return NG_BAD_ARGUMENT; }
    const char *name = h->backend_name ? h->backend_name : "";
    const size_t name_len = strlen(name);
    const size_t need = 28u + name_len;
    if (need > cap) { *why = "hello buffer too small"; return NG_QUOTA; }
    if (name_len > 128) { *why = "backend name longer than 128 bytes"; return NG_BAD_ARGUMENT; }

    put_u32(buf + 0, h->protocol_version);
    put_u32(buf + 4, h->target_arch);
    put_u32(buf + 8, h->max_payload);
    put_u32(buf + 12, h->max_contexts);
    put_u32(buf + 16, h->api_mask);
    put_u32(buf + 20, h->capability_mask);
    put_u32(buf + 24, (uint32_t)name_len);
    memcpy(buf + 28, name, name_len);
    *written = need;
    return NG_OK;
}

ng_status ng_wire_decode_hello(const uint8_t *payload, size_t len, ng_hello *h,
                               char *name_buf, size_t name_cap, const char **why) {
    static const char *dummy = "";
    if (!why) why = &dummy;
    *why = "";
    if (!payload || !h) { *why = "null argument"; return NG_BAD_ARGUMENT; }
    if (len < 28) { *why = "hello shorter than its fixed prefix"; return NG_PROTOCOL; }

    h->protocol_version = get_u32(payload + 0);
    h->target_arch = get_u32(payload + 4);
    h->max_payload = get_u32(payload + 8);
    h->max_contexts = get_u32(payload + 12);
    h->api_mask = get_u32(payload + 16);
    h->capability_mask = get_u32(payload + 20);
    const uint32_t n = get_u32(payload + 24);

    if (n > len - 28) { *why = "hello name length exceeds the payload"; return NG_PROTOCOL; }
    if (n != len - 28) { *why = "trailing bytes after the hello name"; return NG_PROTOCOL; }
    if (n > 128) { *why = "hello name longer than 128 bytes"; return NG_QUOTA; }
    if (h->protocol_version != NG_WIRE_VERSION) { *why = "peer protocol version mismatch"; return NG_PROTOCOL; }
    if (h->max_payload == 0 || h->max_payload > NG_WIRE_MAX_PACKET) {
        *why = "peer max_payload is zero or above our cap";
        return NG_QUOTA;
    }
    if (h->max_contexts == 0 || h->max_contexts > NG_WIRE_MAX_CONTEXTS) {
        *why = "peer max_contexts is zero or above our cap";
        return NG_QUOTA;
    }
    if (name_buf && name_cap) {
        const size_t copy = (n < name_cap - 1) ? n : name_cap - 1;
        memcpy(name_buf, payload + 28, copy);
        name_buf[copy] = 0;
    }
    h->backend_name = name_buf;
    return NG_OK;
}

/* ---- quotas ------------------------------------------------------------- */

ng_status ng_quota_add_blob(ng_quota_session *q, size_t bytes, const char **why) {
    static const char *dummy = "";
    if (!why) why = &dummy;
    *why = "";
    if (!q) { *why = "null quota"; return NG_BAD_ARGUMENT; }
    if (bytes > NG_WIRE_MAX_BLOB_TOTAL - q->blob_total) {
        *why = "session blob aggregate would exceed 16 MiB";
        return NG_QUOTA;
    }
    q->blob_total += bytes;
    q->blob_packets++;
    return NG_OK;
}

void ng_quota_release_blob(ng_quota_session *q, size_t bytes) {
    if (!q) return;
    q->blob_total = (bytes > q->blob_total) ? 0 : q->blob_total - bytes;
}
