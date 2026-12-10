/* ng_protocol.h — NanoGLES wire protocol (NanoGLES-specific, NOT the MBX ABI).
 *
 * Design rules taken from work order §9.1:
 *   - explicit little-endian, encoded byte by byte; never a C struct memcpy and
 *     never sizeof(long);
 *   - fixed 40-byte header, every field at a documented offset;
 *   - lengths are explicit and every one of them is validated against the bytes
 *     actually received, never trusted;
 *   - an unknown version, unknown opcode or malformed payload fails with
 *     NG_PROTOCOL and executes nothing;
 *   - no ObjC objects, process pointers, host paths or commands travel;
 *   - the outbound representation is a pure function of the call, so a captured
 *     packet is reproducible.
 *
 * Header layout (40 bytes, all fields little-endian):
 *   0  u32 magic          0x4E474C31 ("NGL1")
 *   4  u16 version        NG_WIRE_VERSION
 *   6  u16 header_size    NG_WIRE_HEADER_SIZE (40)
 *   8  u32 opcode         ng_packet_op
 *  12  u32 status         ng_status of the reply; 0 in a request
 *  16  u32 session        host-generated session id
 *  20  u32 context        ng_id, 0 when the packet is not context-scoped
 *  24  u32 generation     context generation, to reject stale handles
 *  28  u32 sequence       monotonic per session; replies echo the request's
 *  32  u32 payload_length bytes after this header
 *  36  u32 reserved       must be 0; rejected otherwise
 */
#ifndef NG_PROTOCOL_H
#define NG_PROTOCOL_H

#include <stddef.h>
#include <stdint.h>

#include "ng_backend.h"
#include "ng_ops.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NG_WIRE_MAGIC 0x4E474C31u
#define NG_WIRE_VERSION 1u
#define NG_WIRE_HEADER_SIZE 40u

/* Engineering guardrails (§9.1). These are transport caps, NOT GL limits, and
 * they are deliberately small enough that a malformed guest cannot make the
 * host allocate without bound. */
#define NG_WIRE_MAX_PACKET (1u << 20)        /* 1 MiB per packet            */
#define NG_WIRE_MAX_SHADER (256u << 10)      /* 256 KiB shader source       */
#define NG_WIRE_MAX_CONTEXTS 8u
#define NG_WIRE_MAX_BLOB_TOTAL (16u << 20)   /* 16 MiB per session          */
#define NG_WIRE_MAX_ARGS NG_MAX_ARGS

typedef enum ng_packet_op {
    NG_PKT_INVALID = 0,
    NG_PKT_HELLO = 1,          /* request: client capabilities                */
    NG_PKT_HELLO_ACK = 2,      /* reply: host capabilities + session id       */
    NG_PKT_GOODBYE = 3,
    NG_PKT_CREATE_CONTEXT = 4,
    NG_PKT_DESTROY_CONTEXT = 5,
    NG_PKT_MAKE_CURRENT = 6,
    NG_PKT_GLES_CALL = 7,      /* request: one typed GLES operation           */
    NG_PKT_GLES_REPLY = 8,     /* reply: status + optional bytes + int result */
    NG_PKT_UPLOAD_BLOB = 9,
    NG_PKT_READBACK = 10,
    NG_PKT_FLUSH = 11,
    NG_PKT_FINISH = 12,
    NG_PKT_ERROR = 13,
    NG_PKT_RESET = 14,
    NG_PKT_PING = 15,
    NG_PKT_OP_COUNT
} ng_packet_op;

typedef struct ng_pkt_hdr {
    uint16_t version;
    uint16_t header_size;
    uint32_t opcode;
    uint32_t status;
    uint32_t session;
    uint32_t context;
    uint32_t generation;
    uint32_t sequence;
    uint32_t payload_length;
    uint32_t reserved;
} ng_pkt_hdr;

/* ---- header codec ------------------------------------------------------- */
/* Writes exactly NG_WIRE_HEADER_SIZE bytes. */
void ng_wire_put_header(uint8_t out[NG_WIRE_HEADER_SIZE], const ng_pkt_hdr *h);

/* Reads a header from `len` bytes. Fails with NG_PROTOCOL (and sets *why) when
 * the buffer is too short, the magic is wrong, the version is not this one, the
 * header size is not this one, the reserved word is non-zero, or the declared
 * payload length does not match the bytes actually present. `exact` = 1 requires
 * `len == header + payload`; 0 requires `len >= header + payload`. */
ng_status ng_wire_get_header(const uint8_t *in, size_t len, ng_pkt_hdr *out,
                             int exact, const char **why);

/* ---- GLES call payload -------------------------------------------------- */
/* Payload layout:
 *   u16 op
 *   u16 argc
 *   u32 flags
 *   u64 arg[argc]              (each little-endian, 8 bytes)
 *   u32 blob_length
 *   u8  blob[blob_length]
 *   u32 out_cap                (bytes the sender can receive; 0 for NG_R_INT)
 *
 * `ng_wire_encode_gl_call` writes the payload only (no header). It refuses to
 * encode anything that `ng_gl_call_validate` would reject, so an invalid call
 * cannot leave the process in the first place. */
ng_status ng_wire_encode_gl_call(const ng_gl_call *call, uint8_t *buf, size_t cap,
                                 size_t *written, const char **why);

/* Decodes into `call`. The blob pointer aliases `payload`; the caller keeps that
 * buffer alive for the duration of the backend call. Validated exactly as the
 * local path is, plus wire-specific bounds. */
ng_status ng_wire_decode_gl_call(const uint8_t *payload, size_t len, ng_gl_call *call,
                                 const char **why);

/* ---- GLES reply payload ------------------------------------------------- */
/*   u32 status
 *   i32 result
 *   u32 bytes_length
 *   u8  bytes[bytes_length]
 * The request's out_cap bounds bytes_length; a reply longer than the request's
 * capacity is a protocol error, not a truncation. */
ng_status ng_wire_encode_gl_reply(ng_status status, int32_t result, const void *bytes,
                                  size_t bytes_len, uint8_t *buf, size_t cap,
                                  size_t *written);
ng_status ng_wire_decode_gl_reply(const uint8_t *payload, size_t len, size_t out_cap,
                                  ng_status *status, int32_t *result, const void **bytes,
                                  size_t *bytes_len, const char **why);

/* ---- HELLO payload ------------------------------------------------------ */
/*   u32 protocol_version  u32 target_arch  u32 max_payload
 *   u32 max_contexts      u32 api_mask      u32 capability_mask
 *   u32 backend_name_len  u8 backend_name[]   (UTF-8, no NUL required)
 * Chosen rather than negotiated blindly: HELLO_ACK echoes the peer's version only
 * when it matches, otherwise the host answers with an ERROR and closes. */
typedef struct ng_hello {
    uint32_t protocol_version;
    uint32_t target_arch;      /* NG_ARCH_* */
    uint32_t max_payload;
    uint32_t max_contexts;
    uint32_t api_mask;         /* bit1 = GLES1, bit2 = GLES2 */
    uint32_t capability_mask;
    const char *backend_name;
} ng_hello;

#define NG_ARCH_UNKNOWN 0u
#define NG_ARCH_ARMV7K 1u
#define NG_ARCH_HOST 2u

#define NG_HELLO_CAP_GLES2 1u
#define NG_HELLO_CAP_READBACK (1u << 1)
#define NG_HELLO_CAP_SURFACE (1u << 2)   /* only set when a real drawable exists */

ng_status ng_wire_encode_hello(const ng_hello *h, uint8_t *buf, size_t cap, size_t *written,
                               const char **why);
ng_status ng_wire_decode_hello(const uint8_t *payload, size_t len, ng_hello *h,
                               char *name_buf, size_t name_cap, const char **why);

/* Session quota bookkeeping, kept here so client and host enforce the same
 * numbers. `ng_quota_session` is deliberately tiny and explicit. */
typedef struct ng_quota_session {
    size_t blob_total;      /* bytes currently accounted                    */
    uint32_t blob_packets;  /* count, bounded so a flood is visible         */
} ng_quota_session;

ng_status ng_quota_add_blob(ng_quota_session *q, size_t bytes, const char **why);
void ng_quota_release_blob(ng_quota_session *q, size_t bytes);

#ifdef __cplusplus
}
#endif
#endif /* NG_PROTOCOL_H */
