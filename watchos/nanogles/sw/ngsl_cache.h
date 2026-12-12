/* ngsl_cache.h — precompiled ngsl programs ("NGSB" blob), built on the Mac by
 * tools/ngsl_cachegen.c and loaded by ngsl_compile() instead of compiling.
 *
 * Format v1 (all little-endian, offsets from the start of the blob; see
 * nb05-shader-aot/FORMAT.md). No pointers are stored: every array is an offset +
 * count, and the device validates sizes, jump targets, fast opcodes, interface
 * offsets and the program hash before using a record. A loaded shader borrows its
 * code, init, interface and log arrays from the (read-only, file-backed) blob.
 *
 * Lookup key: SHA-256 of the exact source bytes glShaderSource delivered. The blob
 * is used only if its converter id (SHA-256 of the ngsl sources the generator was
 * built from) and ABI tag equal the ones compiled into this binary; otherwise every
 * compile goes to the runtime compiler. A source that is not in the blob always
 * compiles at run time. Nothing here can make a shader report success that the
 * runtime compiler would not also produce from the same source and compiler. */
#ifndef NGSL_CACHE_H
#define NGSL_CACHE_H

#include <stddef.h>
#include <stdint.h>
#include "ngsl.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NGSB_VERSION 1
#define NGSB_HEADER_SIZE 128
#define NGSB_ENTRY_SIZE 48
#define NGSB_REC_SIZE 88

/* ABI tag: sizeof(ngsl_ins), sizeof(ngsl_var), 1 = IEEE-754 binary32 little-endian, sizeof(int) */
#define NGSB_ABI_TAG ((uint32_t)sizeof(ngsl_ins) | ((uint32_t)sizeof(ngsl_var) << 8) | (1u << 16) | ((uint32_t)sizeof(int) << 24))

typedef struct ngsl_cache_stats {
    unsigned attached;      /* 1 when a blob passed the header checks */
    unsigned reject_reason; /* 0 ok; 1 magic/version, 2 abi, 3 converter, 4 header crc, 5 size */
    unsigned entries;
    unsigned hits, misses, bad_records, stage_mismatch;
    unsigned hash_us, load_us;    /* filled only when a clock is set */
} ngsl_cache_stats;

/* The blob linked into this binary (generated C file); weak, empty by default. */
extern const unsigned char ngsl_cache_blob[];
extern const unsigned ngsl_cache_blob_len;
extern int ngsl_cache_disable;          /* nonzero: never use the blob (A/B and tests) */
extern unsigned (*ngsl_cache_clock)(void); extern unsigned ngsl_cache_tpu;

/* Validate and attach a blob (done lazily with ngsl_cache_blob on the first compile).
 * Returns 0 when attached, else the reject reason. */
int ngsl_cache_attach(const void *blob, size_t len);
/* Look up a source; returns a ready shader (ok = 1, s->borrowed = 1) or NULL. */
ngsl_shader *ngsl_cache_lookup(int stage, const char *src);
/* Build one shader from a record (used by lookup and by the generator's self-check). */
ngsl_shader *ngsl_cache_load_record(const unsigned char *rec, uint32_t len, int stage);
ngsl_cache_stats ngsl_cache_get_stats(void);
const unsigned char *ngsl_converter_id(void);    /* 32 bytes */

void ngsl_sha256(const void *data, size_t n, unsigned char out[32]);

/* in ngsl.c: checks for a program built outside this process, and AOT table lookup */
int ngsl_check_loaded(const ngsl_shader *s);
void ngsl_attach_aot(ngsl_shader *s);

#ifdef __cplusplus
}
#endif
#endif
