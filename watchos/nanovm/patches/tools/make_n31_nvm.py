#!/usr/bin/env python3
"""make_n31_nvm.py -- rewrite a COPY of osfmk/vm/n31_zpager.c to use NanoVM's
nvm_zpool (ADR 0003), capacity feedback (ADR 0005), compression outside the
main lock (audit F5) and same-fill pages (ADR 0002).  Every edit anchors on
text that must occur exactly once; the script refuses to run otherwise.
Usage: make_n31_nvm.py <xnu-tree-copy>   (never point it at nano7-watchos/src/xnu)
"""
import sys, os, re
root = sys.argv[1]
if 'nano7-watchos/src/xnu' in os.path.realpath(root):
    sys.exit('refusing to edit the live nano 7 tree; use an APFS copy')
p = os.path.join(root, 'osfmk/vm/n31_zpager.c')
s = open(p).read()

def rep(a, b):
    global s
    n = s.count(a)
    if n != 1:
        sys.exit('anchor found %d times: %r' % (n, a[:80]))
    s = s.replace(a, b)

def rep_span(start, end, b):
    """replace from start (inclusive) up to end (exclusive)"""
    global s
    i = s.find(start); j = s.find(end, i)
    if i < 0 or j < 0 or s.count(start) != 1:
        sys.exit('span anchor missing: %r' % start[:60])
    s = s[:i] + b + s[j:]

# 1. include
rep('#include <vm/n31_zpager.h>\n', '#include <vm/n31_zpager.h>\n#include <vm/nvm_zpool.h>\n')

# 2. drop size classes and slab descriptor; keep zentry
rep_span('static const uint16_t kClsStride[ZCLS_COUNT]', 'struct zentry {', '')
rep('#define ZSLAB_MAX        3072u   /* Up to 12 MiB compressed pool (~40+ MiB virtual RAM) */\n',
    '#define ZSLAB_MAX        3072u   /* Up to 12 MiB compressed pool (~40+ MiB virtual RAM) */\n'
    '/* NanoVM: largest compressed object kept. 2046 = the old slab limit (default, nvabA/B: 3072\n'
    ' * cost ~960 more pool pages and 2x page-outs); boot-arg nvm_zcap=<bytes> overrides, 512..3072. */\n'
    'static uint32_t gNvmMaxComp = 2046u;\n'
    '#define NVM_MAX_COMP     gNvmMaxComp\n')

# 3. globals
rep('static struct zslab   *gSlabs = NULL;\n', '')
rep('static uint16_t        gFreeSlabHead = ZNONE;\n', '')
rep('static uint16_t        gPartialHead[ZCLS_COUNT];\n', '')
rep('static uint8_t         gCompTmp[2048u];\n',
    '''/* NanoVM: compressed objects live in a log-structured pool (nvm_zpool.c).
 * gZpCompLock serialises the compressor scratch (gCompTmp) so compression
 * runs without gZpLock; gZpLoadLock does the same for decompression.
 * Lock order: gZpCompLock or gZpLoadLock, then gZpLock. */
static struct nvm_zpool gZp;
static lck_mtx_t       gZpCompLock;
static lck_mtx_t       gZpLoadLock;
static uint8_t         gCompTmp[4096u];
static uint8_t         gLoadTmp[4096u];
static uint32_t        gZpStoreCount = 0u;
''')
rep('static uint32_t        gExtTotalCount = 0u;\n',
    'static uint32_t        gExtTotalCount = 0u;\n'
    'static struct { vm_offset_t va; uint32_t bytes; } gExtWin[3];\n')

# 4. allocator: replace zcls_for_len .. zslab_free_handle with the pool glue
rep_span('static inline uint8_t zcls_for_len(uint32_t len)', 'static uint16_t zentry_find(', r'''extern vm_page_t    vm_pages;
extern unsigned int vm_pages_count;
extern unsigned int dp_pages_free;

static boolean_t zp_va_is_ext(const uint8_t *va)
{
    for (uint32_t w = 0; w < 3u; w++)
        if (gExtWin[w].va && (vm_offset_t)va >= gExtWin[w].va &&
            (vm_offset_t)va < gExtWin[w].va + gExtWin[w].bytes)
            return TRUE;
    return FALSE;
}

/* Page provider for nvm_zpool. Called with gZpLock held; vm_page_grab and
 * vm_page_release only take the free-queue spin lock, the same order the
 * old slab code used for vm_page_grab. */
static void *zp_grab(void *ctx)
{
    (void)ctx;
    if (gExtFreeCount > 0u)
        return gExtPool[--gExtFreeCount];
    /* Keep a tiny free-page floor so the pool never starves VM interrupts */
    if (vm_page_free_count <= vm_page_free_reserved + 8u)
        return NULL;
    vm_page_t m = vm_page_grab();
    if (m == VM_PAGE_NULL)
        return NULL;
    return (void *)phys_to_virt((pmap_paddr_t)m->phys_page << PAGE_SHIFT);
}

static vm_page_t zp_va_to_page(const void *va)
{
    ppnum_t pn = (ppnum_t)((((uint32_t)(uintptr_t)va - gVirtBase) + gPhysBase) >> PAGE_SHIFT);
    if (vm_pages_count == 0u)
        return VM_PAGE_NULL;
    ppnum_t first = vm_pages[0].phys_page;
    if (pn >= first && pn - first < vm_pages_count && vm_pages[pn - first].phys_page == pn)
        return &vm_pages[pn - first];
    for (unsigned int i = 0; i < vm_pages_count; i++)   /* holes in vm_pages: slow path */
        if (vm_pages[i].phys_page == pn)
            return &vm_pages[i];
    return VM_PAGE_NULL;
}

static void zp_release(void *ctx, void *va)
{
    (void)ctx;
    if (zp_va_is_ext((const uint8_t *)va)) {
        if (gExtFreeCount < ZEXT_POOL_MAX)
            gExtPool[gExtFreeCount++] = (uint8_t *)va;
        return;
    }
    vm_page_t m = zp_va_to_page(va);
    if (m != VM_PAGE_NULL)
        vm_page_release(m);
    else
        kprintf("N31ZP: nvm release: no vm_page for va %p (page leaked)\n", va);
}

/* ADR 0005: tell the VM how many more pages the pool can really take.
 * vm_fault.c hard-throttles faulting tasks when dp_pages_free gets low, so
 * a full pool now pushes back instead of pretending to have room. */
static void zp_update_capacity(void)
{
    uint32_t nonsame = gZp.st.slots_live - gZp.st.slots_same;
    uint32_t avg = nonsame ? (gZp.st.payload_bytes / nonsame + 4u) : 2048u;
    if (avg < 64u) avg = 64u;
    uint32_t by_pool = (nvm_zpool_headroom(&gZp) * PAGE_SIZE) / avg;
    uint32_t by_entries = (gZpStats.stored_pages < ZENTRY_MAX) ? (ZENTRY_MAX - gZpStats.stored_pages) : 0u;
    dp_pages_free = (by_pool < by_entries) ? by_pool : by_entries;
}

/* Store one page image (compressed, raw or same-filled). Caller holds
 * gZpLock. Returns a handle (slot + 1) or 0 on failure. */
static uint32_t zp_store_obj(const uint8_t *data, uint32_t len, enum nvm_codec codec, uint32_t fill)
{
    int32_t s = nvm_zpool_store(&gZp, data, len, codec, fill);
    if (s < 0)
        return 0u;
    if ((++gZpStoreCount & 15u) == 0u) {
        /* ADR 0003: bounded compaction, harder when the pool is nearly full */
        if (nvm_zpool_headroom(&gZp) * 10u < gZp.max_pool_pages)
            (void)nvm_zpool_compact(&gZp, 80u, 32768u);
        else
            (void)nvm_zpool_compact(&gZp, 60u, 16384u);
    }
    zp_update_capacity();
    return (uint32_t)s + 1u;
}

/* Free a handle. Pool pages that become empty go straight back to the VM
 * through zp_release, so this never hands a page to the caller. */
static vm_page_t zslab_free_handle(uint32_t handle)
{
    if (handle != 0u) {
        nvm_zpool_free(&gZp, handle - 1u);
        zp_update_capacity();
    }
    return VM_PAGE_NULL;
}

''')

# 5. page-in: copy the object out under gZpLock, decompress after dropping it
rep('''    int decomp_rc = -2;
    rel_page = VM_PAGE_NULL;

    lck_mtx_lock(&gZpLock);''', '''    int decomp_rc = -2;
    rel_page = VM_PAGE_NULL;
    enum nvm_codec codec = NVM_C_RAW;
    uint32_t fill = 0u;
    int32_t clen_in = -1;

    lck_mtx_lock(&gZpLoadLock);
    lck_mtx_lock(&gZpLock);''')
rep_span('''        uint32_t handle = gEntries[ei].handle;
        if (handle == ZHANDLE_ZERO) {''', '''    if (rel_page != VM_PAGE_NULL)
        vm_page_release(rel_page);

    if (decomp_rc == 4096) {
        upl_commit(upl''', '''        uint32_t handle = gEntries[ei].handle;
        clen_in = nvm_zpool_load(&gZp, handle - 1u, gLoadTmp, &codec, &fill);
        zentry_unlink_and_free(zp, ei, prev_hash);
        rel_page = zslab_free_handle(handle);
        decomp_rc = (clen_in < 0) ? -3 : 1;   /* 1: decode below, outside gZpLock */
    }
    lck_mtx_unlock(&gZpLock);

    if (decomp_rc == 1) {
        if (codec == NVM_C_SAME) {
            uint32_t *w = (uint32_t *)dst;
            for (uint32_t i = 0; i < PAGE_SIZE / 4u; i++) w[i] = fill;
            decomp_rc = 4096;
        } else if (codec == NVM_C_RAW && clen_in == 4096) {
            memcpy(dst, gLoadTmp, 4096u);
            decomp_rc = 4096;
        } else if (codec == NVM_C_LZ4) {
            decomp_rc = n31_lz4_decompress_4k(gLoadTmp, (uint32_t)clen_in, dst);
        } else {
            decomp_rc = -4;
        }
        if (decomp_rc == 4096)
            gZpStats.pageins++;   /* page-ins are serialised by gZpLoadLock */
    }
    lck_mtx_unlock(&gZpLoadLock);

''')

# 6. page-out: classify and compress before taking gZpLock
rep('''        boolean_t redirtied = FALSE;
        vm_page_t rel_page = VM_PAGE_NULL;

        lck_mtx_lock(&gZpLock);
        if (!zp->terminated) {''', '''        boolean_t redirtied = FALSE;
        vm_page_t rel_page = VM_PAGE_NULL;

        /* NanoVM (audit F5): same-fill test and LZ4 run under gZpCompLock
         * only, so page-ins and object teardown are not blocked meanwhile. */
        uint32_t fill = 0u, plen = 0u;
        const uint8_t *payload = NULL;
        enum nvm_codec codec = NVM_C_RAW;
        lck_mtx_lock(&gZpCompLock);
        if (nvm_page_same_fill(src, &fill)) {
            codec = NVM_C_SAME;
        } else {
            plen = n31_lz4_compress_4k(src, gCompTmp, NVM_MAX_COMP);
            if (plen > 0u) {
                payload = gCompTmp;
                codec = NVM_C_LZ4;
            } else if (must_accept) {
                /* data_initialize / UPL_MSYNC MUST accept incompressible pages cleanly */
                payload = src;
                plen = 4096u;
                codec = NVM_C_RAW;
            }
        }

        lck_mtx_lock(&gZpLock);
        if (!zp->terminated) {''')
rep_span('''                uint32_t new_handle = 0u;
                if (n31_page_is_zero(src)) {''', '''                /* If a user write fault re-dirtied''', '''                uint32_t new_handle = 0u;
                if (codec == NVM_C_SAME || payload != NULL)
                    new_handle = zp_store_obj(payload, plen, codec, fill);

''')
rep('''                    gZpStats.incomp_skips++;
                }
            } else {
                gZpStats.incomp_skips++;
            }
        }
        lck_mtx_unlock(&gZpLock);
''', '''                    gZpStats.incomp_skips++;
                }
            } else {
                gZpStats.incomp_skips++;
            }
        }
        lck_mtx_unlock(&gZpLock);
        lck_mtx_unlock(&gZpCompLock);
''')

# 7. stats and capacity check from the pool's own counters
rep('''    *out = gZpStats;
}''', '''    /* No lock: the [N31-HB] heartbeat calls this from the timer interrupt, where taking
     * gZpLock panics with "thread_invoke: preemption_level 1" (nvabB2; fix found by the
     * NanoGLES session). 32-bit counters on one CPU: a plain copy is a usable snapshot. */
    struct n31_zpager_stats s = gZpStats;
    s.zero_pages     = gZp.st.slots_same;   /* now: all same-filled pages */
    s.comp_pages     = gZp.st.slots_live - gZp.st.slots_same;
    s.comp_bytes     = gZp.st.payload_bytes;
    s.slab_pages     = gZp.st.pool_pages + gZp.st.meta_pages;
    s.ext_slab_pages = gExtTotalCount - gExtFreeCount;
    *out = s;
}''')
rep_span('''    if (gExtFreeCount == 0u &&
        (gZpStats.slab_pages - gZpStats.ext_slab_pages) + 8u >= gZpMaxSlabs)''', '''    if (gZpStats.stored_pages + 64u >= ZENTRY_MAX)''', '''    if (nvm_zpool_headroom(&gZp) < 8u)
        return FALSE;
''')

# 8. init
rep_span('''    gSlabs   = (struct zslab *)kalloc(ZSLAB_MAX * sizeof(struct zslab));''', '''    gZpDmmPort = ipc_port_alloc_kernel();''', '''    lck_mtx_init(&gZpCompLock, gZpLckGrp, LCK_ATTR_NULL);
    lck_mtx_init(&gZpLoadLock, gZpLckGrp, LCK_ATTR_NULL);

    gEntries = (struct zentry *)kalloc(ZENTRY_MAX * sizeof(struct zentry));
    gBuckets = (uint16_t *)kalloc(ZHASH_BUCKETS * sizeof(uint16_t));
    if (!gEntries || !gBuckets) {
        kprintf("N31ZP: metadata alloc failed\\n");
        return;
    }
    bzero(gEntries, ZENTRY_MAX * sizeof(struct zentry));
    memset(gBuckets, 0xff, ZHASH_BUCKETS * sizeof(uint16_t));

    for (uint32_t i = 0; i < ZENTRY_MAX; i++)
        gEntries[i].hash_next = (i + 1u < ZENTRY_MAX) ? (uint16_t)(i + 1u) : ZNONE;
    gFreeEntryHead = 0u;

''')
rep('''        if (va) {
            uint32_t npg = kExtWins[w].bytes >> PAGE_SHIFT;''', '''        if (va) {
            gExtWin[w].va = va;
            gExtWin[w].bytes = kExtWins[w].bytes;
            uint32_t npg = kExtWins[w].bytes >> PAGE_SHIFT;''')
rep('''    gZpStats.enabled = 1u;
    gZpEnabled = TRUE;

    /* Tell vm_fault.c NEED_TO_HARD_THROTTLE_THIS_TASK() that swap space is plentiful! */
    extern unsigned int dp_pages_free;
    dp_pages_free = ZENTRY_MAX;
''', '''    if (PE_parse_boot_argn("nvm_zcap", &gNvmMaxComp, sizeof(gNvmMaxComp))) {
        if (gNvmMaxComp < 512u) gNvmMaxComp = 512u;
        if (gNvmMaxComp > 3072u) gNvmMaxComp = 3072u;
    }
    static const struct nvm_page_ops kZpOps = { zp_grab, zp_release, NULL };
    nvm_zpool_init(&gZp, &kZpOps, gZpMaxSlabs + gExtTotalCount);

    gZpStats.enabled = 1u;
    gZpEnabled = TRUE;

    /* ADR 0005: real remaining capacity, updated on every store and free */
    zp_update_capacity();
''')
rep('''    kprintf("N31ZP: IN-RAM LZ4 VM COMPRESSOR ONLINE (cap=%u MiB + %u KiB ext slabs, max=%u virt pages, meta=%u KiB)\\n",
            max_mb, gExtTotalCount * 4u, ZENTRY_MAX,
            (uint32_t)((ZSLAB_MAX * sizeof(struct zslab) +
                        ZENTRY_MAX * sizeof(struct zentry) +''', '''    kprintf("N31ZP: NanoVM zpool ONLINE (cap=%u MiB + %u KiB ext pages, max=%u virt pages, fixed meta=%u KiB, pool meta on demand)\\n",
            max_mb, gExtTotalCount * 4u, ZENTRY_MAX,
            (uint32_t)((ZENTRY_MAX * sizeof(struct zentry) +''')

# 9. unused now
rep_span('static boolean_t n31_page_is_zero(const uint8_t *src)', '/* ====', '')

open(p, 'w').write(s)

# 10. build file list
f = os.path.join(root, 'osfmk/conf/files.arm')
t = open(f).read()
a = 'osfmk/vm/n31_zpager.c                  standard\n'
if 'nvm_zpool.c' not in t:
    assert t.count(a) == 1
    t = t.replace(a, a + 'osfmk/vm/nvm_zpool.c                   standard\n')
    open(f, 'w').write(t)
print('ok')
