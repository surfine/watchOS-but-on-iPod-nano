/*
 * nvm_zpool.c -- see nvm_zpool.h. Portable C99, no libc beyond memcpy/memset.
 */
#include "nvm_zpool.h"
#ifdef KERNEL
extern void *memcpy(void *, const void *, __SIZE_TYPE__);
extern void *memset(void *, int, __SIZE_TYPE__);
#else
#include <string.h>
#endif

#define END32 0xffffffffu
#define HDR   4u
#define SLOT_FREE 0xffu

static inline uint32_t al4(uint32_t n) { return (n + 3u) & ~3u; }

static struct nvm_slot *slotp(struct nvm_zpool *z, uint32_t i)
{
    return &z->slot_pg[i / NVM_SLOTS_PER_META_PAGE][i % NVM_SLOTS_PER_META_PAGE];
}

#define SEGS_PER_PAGE (NVM_PAGE / sizeof(struct nvm_seg))
static struct nvm_seg *segp(struct nvm_zpool *z, uint32_t i)
{
    return &z->seg_pg[i / SEGS_PER_PAGE][i % SEGS_PER_PAGE];
}

static uint32_t total_pages(const struct nvm_zpool *z)
{
    return z->st.pool_pages + z->st.meta_pages;
}

static void *take_page(struct nvm_zpool *z)
{
    if (total_pages(z) >= z->max_pool_pages)
        return NULL;
    return z->ops.grab(z->ops.ctx);
}

void nvm_zpool_init(struct nvm_zpool *z, const struct nvm_page_ops *ops, uint32_t max_pool_pages)
{
    memset(z, 0, sizeof(*z));
    z->ops = *ops;
    z->max_pool_pages = max_pool_pages;
    z->free_slot = END32;
    z->free_seg = END32;
    z->cur = END32;
}

void nvm_zpool_destroy(struct nvm_zpool *z)
{
    for (uint32_t s = 0; s < z->nsegs_cap; s++) {
        struct nvm_seg *g = segp(z, s);
        for (uint32_t k = 0; k < NVM_SEG_PAGES; k++)
            if (g->pg[k]) z->ops.release(z->ops.ctx, g->pg[k]);
    }
    for (uint32_t i = 0; i < sizeof(z->slot_pg) / sizeof(z->slot_pg[0]); i++)
        if (z->slot_pg[i]) z->ops.release(z->ops.ctx, z->slot_pg[i]);
    for (uint32_t i = 0; i < sizeof(z->seg_pg) / sizeof(z->seg_pg[0]); i++)
        if (z->seg_pg[i]) z->ops.release(z->ops.ctx, z->seg_pg[i]);
    memset(z, 0, sizeof(*z));
}

int nvm_page_same_fill(const void *page, uint32_t *word)
{
    const uint32_t *w = (const uint32_t *)page;
    uint32_t v = w[0];
    for (uint32_t i = 1; i < NVM_PAGE / 4u; i++)
        if (w[i] != v) return 0;
    *word = v;
    return 1;
}

static int32_t slot_alloc(struct nvm_zpool *z)
{
    if (z->free_slot == END32) {
        if (z->nslots_cap >= NVM_MAX_SLOTS)
            return NVM_ENOSPC;
        struct nvm_slot *pg = (struct nvm_slot *)take_page(z);
        if (!pg)
            return NVM_ENOSPC;
        z->st.meta_pages++;
        z->slot_pg[z->nslots_cap / NVM_SLOTS_PER_META_PAGE] = pg;
        uint32_t base = z->nslots_cap, n = NVM_SLOTS_PER_META_PAGE;
        if (base + n > NVM_MAX_SLOTS) n = NVM_MAX_SLOTS - base;
        for (uint32_t i = n; i-- > 0;) {
            pg[i].codec = SLOT_FREE;
            pg[i].loc = z->free_slot;
            z->free_slot = base + i;
        }
        z->nslots_cap = base + n;
    }
    uint32_t s = z->free_slot;
    z->free_slot = slotp(z, s)->loc;
    return (int32_t)s;
}

static void slot_release(struct nvm_zpool *z, uint32_t s)
{
    struct nvm_slot *p = slotp(z, s);
    p->codec = SLOT_FREE;
    p->loc = z->free_slot;
    z->free_slot = s;
}

static int32_t seg_alloc(struct nvm_zpool *z)
{
    if (z->free_seg == END32) {
        if (z->nsegs_cap >= NVM_MAX_SEGS)
            return NVM_ENOSPC;
        struct nvm_seg *pg = (struct nvm_seg *)take_page(z);
        if (!pg)
            return NVM_ENOSPC;
        memset(pg, 0, NVM_PAGE);
        z->st.meta_pages++;
        z->seg_pg[z->nsegs_cap / SEGS_PER_PAGE] = pg;
        uint32_t base = z->nsegs_cap, n = SEGS_PER_PAGE;
        if (base + n > NVM_MAX_SEGS) n = NVM_MAX_SEGS - base;
        for (uint32_t i = n; i-- > 0;) {
            pg[i].next_free = (uint16_t)(z->free_seg == END32 ? 0xffffu : z->free_seg);
            z->free_seg = base + i;
        }
        z->nsegs_cap = base + n;
    }
    uint32_t s = z->free_seg;
    struct nvm_seg *g = segp(z, s);
    z->free_seg = (g->next_free == 0xffffu) ? END32 : g->next_free;
    g->used = g->live = g->nobj = 0;
    return (int32_t)s;
}

static void seg_release(struct nvm_zpool *z, uint32_t s)
{
    struct nvm_seg *g = segp(z, s);
    for (uint32_t k = 0; k < NVM_SEG_PAGES; k++) {
        if (g->pg[k]) {
            z->ops.release(z->ops.ctx, g->pg[k]);
            g->pg[k] = NULL;
            z->st.pool_pages--;
        }
    }
    g->used = g->live = g->nobj = 0;
    g->next_free = (uint16_t)(z->free_seg == END32 ? 0xffffu : z->free_seg);
    z->free_seg = s;
    z->st.seg_live--;
    if (z->cur == s) z->cur = END32;
}

/* copy n bytes in/out of a segment at byte offset off, across page boundaries */
static void seg_copy(struct nvm_seg *g, uint32_t off, void *buf, uint32_t n, int out)
{
    uint8_t *b = (uint8_t *)buf;
    while (n) {
        uint32_t pi = off / NVM_PAGE, po = off % NVM_PAGE, k = NVM_PAGE - po;
        if (k > n) k = n;
        if (out) memcpy(b, g->pg[pi] + po, k);
        else memcpy(g->pg[pi] + po, b, k);
        b += k; off += k; n -= k;
    }
}

/* make sure pages backing [used, used+need) exist; returns 0 or ENOSPC */
static int seg_reserve(struct nvm_zpool *z, struct nvm_seg *g, uint32_t need)
{
    uint32_t end = g->used * 4u + need;
    for (uint32_t k = (g->used * 4u) / NVM_PAGE; k <= (end - 1u) / NVM_PAGE; k++) {
        if (!g->pg[k]) {
            uint8_t *p = (uint8_t *)take_page(z);
            if (!p) return NVM_ENOSPC;
            g->pg[k] = p;
            z->st.pool_pages++;
        }
    }
    return NVM_OK;
}

static int append(struct nvm_zpool *z, uint32_t slot, const void *data, uint32_t len, uint32_t *loc)
{
    uint32_t need = HDR + al4(len);
    for (int tries = 0; tries < 2; tries++) {
        if (z->cur == END32) {
            int32_t s = seg_alloc(z);
            if (s < 0) return NVM_ENOSPC;
            z->cur = (uint32_t)s;
            z->st.seg_live++;
        }
        struct nvm_seg *g = segp(z, z->cur);
        if (g->used * 4u + need <= NVM_SEG_BYTES) {
            if (seg_reserve(z, g, need) != NVM_OK) {
                if (g->nobj == 0) seg_release(z, z->cur);
                return NVM_ENOSPC;
            }
            uint32_t off = g->used * 4u;
            uint16_t hdr[2] = { (uint16_t)slot, (uint16_t)len };
            seg_copy(g, off, hdr, HDR, 0);
            seg_copy(g, off + HDR, (void *)(uintptr_t)data, len, 0);
            g->used += (uint16_t)(need / 4u);
            g->live += (uint16_t)(need / 4u);
            g->nobj++;
            *loc = (z->cur << 12) | (off / 4u);
            return NVM_OK;
        }
        /* segment full: close it and open a new one */
        if (g->nobj == 0) seg_release(z, z->cur);
        z->cur = END32;
    }
    return NVM_ENOSPC;
}

int32_t nvm_zpool_store(struct nvm_zpool *z, const void *data, uint32_t len,
                        enum nvm_codec codec, uint32_t same)
{
    if (codec != NVM_C_SAME && (len == 0 || len > NVM_PAGE || !data))
        return NVM_EINVAL;
    int32_t s = slot_alloc(z);
    if (s < 0) { z->st.enospc++; return NVM_ENOSPC; }
    struct nvm_slot *p = slotp(z, (uint32_t)s);
    p->flags = 0;
    if (codec == NVM_C_SAME) {
        p->loc = same; p->len = 0; p->codec = NVM_C_SAME;
        z->st.slots_live++; z->st.slots_same++;
        return s;
    }
    uint32_t loc;
    if (append(z, (uint32_t)s, data, len, &loc) != NVM_OK) {
        slot_release(z, (uint32_t)s);
        z->st.enospc++;
        return NVM_ENOSPC;
    }
    p = slotp(z, (uint32_t)s);
    p->loc = loc; p->len = (uint16_t)len; p->codec = (uint8_t)codec;
    z->st.slots_live++;
    z->st.payload_bytes += len;
    return s;
}

int32_t nvm_zpool_load(struct nvm_zpool *z, uint32_t slot, void *out,
                       enum nvm_codec *codec, uint32_t *same)
{
    if (slot >= z->nslots_cap) return NVM_EINVAL;
    struct nvm_slot *p = slotp(z, slot);
    if (p->codec == SLOT_FREE) return NVM_EINVAL;
    *codec = (enum nvm_codec)p->codec;
    if (p->codec == NVM_C_SAME) { *same = p->loc; return 0; }
    struct nvm_seg *g = segp(z, p->loc >> 12);
    uint32_t off = (p->loc & 0xfffu) * 4u;
    uint16_t hdr[2];
    seg_copy(g, off, hdr, HDR, 1);
    if (hdr[0] != (uint16_t)slot || hdr[1] != p->len) return NVM_ECORRUPT;
    seg_copy(g, off + HDR, out, p->len, 1);
    return p->len;
}

void nvm_zpool_free(struct nvm_zpool *z, uint32_t slot)
{
    if (slot >= z->nslots_cap) return;
    struct nvm_slot *p = slotp(z, slot);
    if (p->codec == SLOT_FREE) return;
    if (p->codec == NVM_C_SAME) {
        z->st.slots_same--;
    } else {
        uint32_t si = p->loc >> 12;
        struct nvm_seg *g = segp(z, si);
        g->live -= (uint16_t)((HDR + al4(p->len)) / 4u);
        g->nobj--;
        z->st.payload_bytes -= p->len;
        if (g->nobj == 0 && si != z->cur)
            seg_release(z, si);
    }
    z->st.slots_live--;
    slot_release(z, slot);
}

uint32_t nvm_zpool_compact(struct nvm_zpool *z, uint32_t pct_live, uint32_t max_bytes)
{
    /* static, not on the stack: kernel stacks are small, and the caller
     * already serialises all calls on one pool (see nvm_zpool.h) */
    static uint8_t buf[NVM_PAGE];
    uint32_t released = 0, moved = 0;
    for (uint32_t si = 0; si < z->nsegs_cap && moved < max_bytes; si++) {
        struct nvm_seg *g = segp(z, si);
        if (si == z->cur || g->nobj == 0 || g->pg[0] == NULL) continue;
        if ((uint32_t)g->live * 100u >= (uint32_t)g->used * pct_live) continue;
        if (g->used * 4u < NVM_SEG_BYTES / 2u) continue;   /* only closed, mostly-written segs */
        uint32_t off = 0, end = g->used * 4u;
        while (off < end && g->nobj) {
            uint16_t hdr[2];
            seg_copy(g, off, hdr, HDR, 1);
            uint32_t sz = HDR + al4(hdr[1]);
            struct nvm_slot *p = (hdr[0] < z->nslots_cap) ? slotp(z, hdr[0]) : NULL;
            if (p && p->codec != SLOT_FREE && p->codec != NVM_C_SAME &&
                p->loc == ((si << 12) | (off / 4u))) {
                seg_copy(g, off + HDR, buf, hdr[1], 1);
                uint32_t loc;
                if (append(z, hdr[0], buf, hdr[1], &loc) != NVM_OK)
                    return released;            /* out of room: stop, nothing lost */
                p->loc = loc;
                g->live -= (uint16_t)(sz / 4u);
                g->nobj--;
                moved += hdr[1];
                z->st.moved_bytes += hdr[1];
            }
            off += sz;
        }
        if (g->nobj == 0) {
            for (uint32_t k = 0; k < NVM_SEG_PAGES; k++) released += g->pg[k] != NULL;
            seg_release(z, si);
            z->st.compactions++;
        }
    }
    return released;
}

uint32_t nvm_zpool_headroom(const struct nvm_zpool *z)
{
    uint32_t t = total_pages(z);
    return t >= z->max_pool_pages ? 0 : z->max_pool_pages - t;
}
