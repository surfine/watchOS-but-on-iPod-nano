/* Extracted verbatim from nano7-watchos/src/xnu/osfmk/vm/n31_zpager.c lines 49-248 by tools/extract_n31lz4.sh
 * for host/ARM1176 benchmarking. Do not edit; re-run the script. */
#include "n31lz4_shim.h"
#define LZ4_HASH_LOG   10u
#define LZ4_HASH_SIZE  (1u << LZ4_HASH_LOG)
#define LZ4_MIN_MATCH  4u
#define LZ4_MFLIMIT    12u
#define LZ4_LASTLIT    5u

static inline __attribute__((always_inline)) uint32_t lz4_rd32(const uint8_t *p)
{
    uint32_t v;
    __builtin_memcpy(&v, p, sizeof(v));
    return v;
}

static inline __attribute__((always_inline)) uint32_t lz4_hash4(uint32_t v)
{
    return (v * 2654435761u) >> (32u - LZ4_HASH_LOG);
}

static uint16_t gLz4Htab[LZ4_HASH_SIZE];

/* Compress 4096 bytes from src into dst (capacity dst_cap <= 2046).
 * Uses ARMv7 unaligned 32-bit loads + standard LZ4 acceleration skip-step
 * + 32-bit match-extension for ~5x faster compression on Cortex-A5.
 * Returns compressed byte count (1..dst_cap) or 0 if incompressible. */
static uint32_t n31_lz4_compress_4k(const uint8_t *src, uint8_t *dst, uint32_t dst_cap)
{
    const uint32_t src_len = 4096u;
    const uint32_t mflimit = src_len - LZ4_MFLIMIT;
    const uint32_t matchlimit = src_len - LZ4_LASTLIT;

    /* 0xFFFF = empty hash slot */
    memset(gLz4Htab, 0xff, sizeof(gLz4Htab));

    uint32_t ip = 0;
    uint32_t anchor = 0;
    uint32_t op = 0;

    while (ip < mflimit) {
        uint32_t v = lz4_rd32(src + ip);
        uint32_t h = lz4_hash4(v);
        uint32_t ref = gLz4Htab[h];
        gLz4Htab[h] = (uint16_t)ip;

        if (ref == 0xffffu || ip <= ref || (ip - ref) > 4095u || lz4_rd32(src + ref) != v) {
            ip += 1u + ((ip - anchor) >> 6);
            continue;
        }

        /* Emit literals [anchor .. ip) */
        uint32_t lit_len = ip - anchor;
        uint32_t extra_lit = (lit_len >= 15u) ? (1u + (lit_len - 15u) / 255u) : 0u;
        if (op + 1u + extra_lit + lit_len + 2u >= dst_cap)
            return 0;

        uint32_t tok_pos = op++;
        if (lit_len >= 15u) {
            dst[tok_pos] = 0xf0u;
            uint32_t rem = lit_len - 15u;
            while (rem >= 255u) { dst[op++] = 255u; rem -= 255u; }
            dst[op++] = (uint8_t)rem;
        } else {
            dst[tok_pos] = (uint8_t)(lit_len << 4);
        }
        if (lit_len) {
            memcpy(dst + op, src + anchor, lit_len);
            op += lit_len;
        }

        /* Emit 16-bit LE match offset */
        uint32_t off = ip - ref;
        dst[op++] = (uint8_t)(off & 0xffu);
        dst[op++] = (uint8_t)((off >> 8) & 0xffu);

        /* Measure match length (32-bit word step, then tail bytes) */
        uint32_t mlen = LZ4_MIN_MATCH;
        while (ip + mlen + 4u <= matchlimit) {
            uint32_t diff = lz4_rd32(src + ref + mlen) ^ lz4_rd32(src + ip + mlen);
            if (diff != 0u) {
                mlen += (uint32_t)(__builtin_ctz(diff) >> 3);
                goto match_done;
            }
            mlen += 4u;
        }
        while (ip + mlen < matchlimit && src[ref + mlen] == src[ip + mlen])
            mlen++;
match_done:

        uint32_t enc_mlen = mlen - LZ4_MIN_MATCH;
        if (enc_mlen >= 15u) {
            dst[tok_pos] |= 0x0fu;
            uint32_t rem = enc_mlen - 15u;
            while (rem >= 255u) {
                if (op >= dst_cap) return 0;
                dst[op++] = 255u;
                rem -= 255u;
            }
            if (op >= dst_cap) return 0;
            dst[op++] = (uint8_t)rem;
        } else {
            dst[tok_pos] |= (uint8_t)enc_mlen;
        }

        ip += mlen;
        anchor = ip;
        if (ip < mflimit && ip >= 2u) {
            gLz4Htab[lz4_hash4(lz4_rd32(src + ip - 2u))] = (uint16_t)(ip - 2u);
        }
    }

    /* Emit final trailing literals */
    uint32_t last_lit = src_len - anchor;
    uint32_t extra_lit = (last_lit >= 15u) ? (1u + (last_lit - 15u) / 255u) : 0u;
    if (op + 1u + extra_lit + last_lit > dst_cap)
        return 0;

    if (last_lit >= 15u) {
        dst[op++] = 0xf0u;
        uint32_t rem = last_lit - 15u;
        while (rem >= 255u) { dst[op++] = 255u; rem -= 255u; }
        dst[op++] = (uint8_t)rem;
    } else {
        dst[op++] = (uint8_t)(last_lit << 4);
    }
    if (last_lit) {
        memcpy(dst + op, src + anchor, last_lit);
        op += last_lit;
    }
    return op;
}

/* Decompress LZ4 block into 4096-byte dst. Returns 4096 on success, -1 on error. */
static int n31_lz4_decompress_4k(const uint8_t *src, uint32_t src_len, uint8_t *dst)
{
    uint32_t ip = 0;
    uint32_t op = 0;

    while (ip < src_len) {
        uint8_t tok = src[ip++];
        uint32_t lit_len = (uint32_t)(tok >> 4);
        if (lit_len == 15u) {
            uint8_t b;
            do {
                if (ip >= src_len) return -1;
                b = src[ip++];
                lit_len += b;
            } while (b == 255u);
        }
        if (ip + lit_len > src_len || op + lit_len > 4096u)
            return -1;
        if (lit_len) {
            memcpy(dst + op, src + ip, lit_len);
            ip += lit_len;
            op += lit_len;
        }
        if (ip >= src_len)
            break;

        if (ip + 2u > src_len)
            return -1;
        uint32_t off = (uint32_t)src[ip] | ((uint32_t)src[ip + 1u] << 8);
        ip += 2u;
        if (off == 0u || off > op)
            return -1;

        uint32_t mlen = (uint32_t)(tok & 0x0fu) + LZ4_MIN_MATCH;
        if ((tok & 0x0fu) == 15u) {
            uint8_t b;
            do {
                if (ip >= src_len) return -1;
                b = src[ip++];
                mlen += b;
            } while (b == 255u);
        }
        if (op + mlen > 4096u)
            return -1;

        uint32_t mpos = op - off;
        /* Overlap-safe byte copy (fast path when non-overlapping) */
        if (off >= mlen) {
            memcpy(dst + op, dst + mpos, mlen);
            op += mlen;
        } else {
            for (uint32_t k = 0; k < mlen; k++)
                dst[op++] = dst[mpos + k];
        }
    }
    return (op == 4096u) ? 4096 : -1;
}

static boolean_t n31_page_is_zero(const uint8_t *src)
{
    const uint64_t *q = (const uint64_t *)src;
    uint64_t acc = 0;
    for (uint32_t i = 0; i < 4096u / 8u; i += 4u) {
        acc |= q[i] | q[i + 1u] | q[i + 2u] | q[i + 3u];
        if (acc != 0ULL) return FALSE;
    }
    return TRUE;
}

