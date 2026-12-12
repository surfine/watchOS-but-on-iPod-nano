/*
 * nvm_zpool.h -- compressed-page store for low-memory XNU (NanoVM).
 *
 * Log-structured segments, as in XNU's vm_compressor c_segments (APSL),
 * sized for a 64 MiB machine:
 *  - a segment is NVM_SEG_PAGES physical pages (default 4 = 16 KiB) that
 *    need not be contiguous; objects are appended at 4-byte granularity and
 *    may straddle a page boundary (copied in two parts);
 *  - every object carries a 4-byte header {u16 slot, u16 len}, so compaction
 *    can walk a segment and find the owning slot;
 *  - same-filled pages (all 32-bit words equal, including zero) take no pool
 *    space: the value lives in the slot;
 *  - each slot is 8 bytes and records the codec, so the codec policy can
 *    change at run time without invalidating stored pages;
 *  - metadata (slot table, segment table) grows on demand from pages the
 *    caller provides, and every pool and metadata page is counted, so the
 *    kernel can report the real footprint (no hidden pages).
 * No allocation happens inside the store/load fast path except taking a
 * free page from the provider, which the caller may refuse (returns
 * NVM_ENOSPC). Not thread-safe: the caller holds its lock around calls.
 */
#ifndef NVM_ZPOOL_H
#define NVM_ZPOOL_H
#ifdef KERNEL
#include <stdint.h>          /* XNU has no <stddef.h>; NULL comes from the includer */
#ifndef NULL
#define NULL ((void *)0)
#endif
#else
#include <stdint.h>
#include <stddef.h>
#endif

#define NVM_PAGE        4096u
#define NVM_SEG_PAGES   4u
#define NVM_SEG_BYTES   (NVM_PAGE * NVM_SEG_PAGES)
#define NVM_MAX_SEGS    4096u     /* 64 MiB of pool, more than the machine has */
#define NVM_SLOTS_PER_META_PAGE (NVM_PAGE / 8u)
#define NVM_MAX_SLOTS   65535u    /* u16 back-reference in the object header */

enum nvm_codec { NVM_C_RAW = 0, NVM_C_LZ4 = 1, NVM_C_WKDM = 2, NVM_C_SAME = 3 };

enum { NVM_OK = 0, NVM_ENOSPC = -1, NVM_EINVAL = -2, NVM_ECORRUPT = -3 };

/* page provider: returns a kernel-virtual pointer to a 4 KiB page or NULL */
struct nvm_page_ops {
    void *(*grab)(void *ctx);
    void  (*release)(void *ctx, void *page);
    void  *ctx;
};

struct nvm_slot {           /* 8 bytes */
    uint32_t loc;           /* SAME: the fill word; else seg<<12 | off/4 */
    uint16_t len;           /* compressed bytes (payload, without header) */
    uint8_t  codec;         /* enum nvm_codec; 0xff = free */
    uint8_t  flags;         /* NVM_SF_* (age bits for the reclaim policy) */
};

struct nvm_seg {
    uint8_t *pg[NVM_SEG_PAGES];
    uint16_t used;          /* bytes appended (incl. headers), 4-aligned, /4 */
    uint16_t live;          /* live bytes (incl. headers) /4 */
    uint16_t nobj;          /* live objects */
    uint16_t next_free;     /* free-segment list */
};

struct nvm_zpool_stats {
    uint32_t slots_live, slots_same;
    uint32_t seg_live;              /* segments holding data */
    uint32_t pool_pages;            /* pages in segments */
    uint32_t meta_pages;            /* pages holding slot/segment tables */
    uint32_t payload_bytes;         /* live compressed bytes, without headers */
    uint32_t compactions, moved_bytes;
    uint32_t enospc;
};

struct nvm_zpool {
    struct nvm_page_ops ops;
    uint32_t max_pool_pages;        /* hard cap (pool + metadata) */
    /* slot table: array of meta pages, each 512 slots */
    struct nvm_slot *slot_pg[(NVM_MAX_SLOTS + NVM_SLOTS_PER_META_PAGE - 1) / NVM_SLOTS_PER_META_PAGE];
    uint32_t nslots_cap;
    uint32_t free_slot;             /* singly linked through slot.loc, 0xffffffff end */
    /* segment table: fixed array of descriptors (NVM_MAX_SEGS * 24 B = 96 KiB
     * would be too much fixed metadata), so it is paged too */
    struct nvm_seg *seg_pg[(NVM_MAX_SEGS * sizeof(struct nvm_seg) + NVM_PAGE - 1) / NVM_PAGE];
    uint32_t nsegs_cap;
    uint32_t free_seg;              /* 0xffff end */
    uint32_t cur;                   /* segment being appended, 0xffffffff none */
    struct nvm_zpool_stats st;
};

void nvm_zpool_init(struct nvm_zpool *z, const struct nvm_page_ops *ops, uint32_t max_pool_pages);
void nvm_zpool_destroy(struct nvm_zpool *z);

/* Store one compressed object. data==NULL with codec NVM_C_SAME stores the
 * fill word `same`. Returns slot id >= 0 or NVM_ENOSPC. */
int32_t nvm_zpool_store(struct nvm_zpool *z, const void *data, uint32_t len,
                        enum nvm_codec codec, uint32_t same);
/* Copy the object out (len bytes) into out (>= 4096 B); returns len, sets *codec, *same. */
int32_t nvm_zpool_load(struct nvm_zpool *z, uint32_t slot, void *out,
                       enum nvm_codec *codec, uint32_t *same);
void nvm_zpool_free(struct nvm_zpool *z, uint32_t slot);

/* Compact: move live objects out of segments whose live fraction is below
 * pct_live (e.g. 50) into the append segment; release emptied segments.
 * Bounded by max_bytes of copying. Returns pages released. */
uint32_t nvm_zpool_compact(struct nvm_zpool *z, uint32_t pct_live, uint32_t max_bytes);

/* Pages the pool would need to take before the next store could fail. */
uint32_t nvm_zpool_headroom(const struct nvm_zpool *z);

/* Fill-word test used by the pager before compressing. */
int nvm_page_same_fill(const void *page, uint32_t *word);

#endif
