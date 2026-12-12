#!/usr/bin/env python3
"""NanoVM patch 0004: two items of 0001, split out onto the ORIGINAL slab zpager, each behind
its own boot-arg so one kernel measures them one at a time (default: both off = old behaviour).

  nvm_samefill=1  (b) a page whose 4 KiB are one repeated 32-bit word is stored as 0 bytes
                  (handle ZHANDLE_SAME + the word in a side table), not only all-zero pages.
  nvm_realcap=1   (c) dp_pages_free tracks the pool's real remaining capacity (entries left,
                  and free slab pages times the current compression ratio) instead of the
                  constant ZENTRY_MAX, so vm_fault's hard throttle sees a pool that is filling.

    python3 -I make_n31_split.py <copy>/xnu      (copy must NOT carry 0001)
"""
import os, sys
x = os.path.abspath(sys.argv[1])
if "nano7-watchos" in x: sys.exit("refusing to patch a live tree")
p = os.path.join(x, "osfmk/vm/n31_zpager.c"); s = open(p).read()
assert "nvm_zpool" not in s, "0004 goes on the original zpager, not on 0001"
def rep(a, b):
    global s
    if s.count(a) != 1: sys.exit("anchor %dx: %r" % (s.count(a), a[:80]))
    s = s.replace(a, b)

rep('#define ZHANDLE_ZERO     0xffffffffu\n', '''#define ZHANDLE_ZERO     0xffffffffu
#define ZHANDLE_SAME     0xfffffffeu   /* NanoVM 0004(b): same-filled page, word in gSameFill[entry] */
static uint32_t  gNvmSameFill, gNvmRealCap, gNvmSameCount;
static uint32_t *gSameFill;            /* ZENTRY_MAX words, only when nvm_samefill=1 */
''')
# helpers after n31_page_is_zero
rep('''        if (acc != 0ULL) return FALSE;
    }
    return TRUE;
}
''', '''        if (acc != 0ULL) return FALSE;
    }
    return TRUE;
}

static boolean_t n31_page_same_fill(const uint8_t *src, uint32_t *fill)
{
    const uint32_t *w = (const uint32_t *)src;
    uint32_t v = w[0];
    for (uint32_t i = 1; i < 1024u; i++)
        if (w[i] != v) return FALSE;
    *fill = v;
    return TRUE;
}
''')
rep('''    if (handle == ZHANDLE_ZERO) {
        if (gZpStats.zero_pages > 0u) gZpStats.zero_pages--;
        return VM_PAGE_NULL;
    }
''', '''    if (handle == ZHANDLE_ZERO || handle == ZHANDLE_SAME) {
        if (gZpStats.zero_pages > 0u) gZpStats.zero_pages--;
        if (handle == ZHANDLE_SAME && gNvmSameCount > 0u) gNvmSameCount--;
        return VM_PAGE_NULL;
    }
''')
# page-in
rep('''        if (handle == ZHANDLE_ZERO) {
            bzero(dst, PAGE_SIZE);
            decomp_rc = 4096;
        } else {''', '''        if (handle == ZHANDLE_ZERO) {
            bzero(dst, PAGE_SIZE);
            decomp_rc = 4096;
        } else if (handle == ZHANDLE_SAME) {
            uint32_t *w = (uint32_t *)dst, f = gSameFill[ei];
            for (uint32_t q = 0; q < 1024u; q++) w[q] = f;
            decomp_rc = 4096;
        } else {''')
# page-out
rep('''                uint32_t new_handle = 0u;
                if (n31_page_is_zero(src)) {
                    new_handle = ZHANDLE_ZERO;
                    gZpStats.zero_pages++;
                } else {''', '''                uint32_t new_handle = 0u, same_word = 0u;
                if (n31_page_is_zero(src)) {
                    new_handle = ZHANDLE_ZERO;
                    gZpStats.zero_pages++;
                } else if (gSameFill && n31_page_same_fill(src, &same_word)) {
                    new_handle = ZHANDLE_SAME;
                    gZpStats.zero_pages++;
                    gNvmSameCount++;
                } else {''')
rep('''                    if (existing != ZNONE) {
                        rel_page = zslab_free_handle(gEntries[existing].handle);
                        gEntries[existing].handle = new_handle;
                    } else {''', '''                    if (existing != ZNONE) {
                        rel_page = zslab_free_handle(gEntries[existing].handle);
                        gEntries[existing].handle = new_handle;
                        if (new_handle == ZHANDLE_SAME) gSameFill[existing] = same_word;
                    } else {''')
rep('''                        e->handle = new_handle;
''', '''                        e->handle = new_handle;
                        if (new_handle == ZHANDLE_SAME) gSameFill[ei] = same_word;
''')
# (c) real capacity: recompute after every store / page-in under gZpLock
rep('''static vm_page_t zslab_free_handle(uint32_t handle)
{''', '''static void nvm_realcap_update(void)
{
    if (!gNvmRealCap) return;
    extern unsigned int dp_pages_free;
    uint32_t local = gZpStats.slab_pages - gZpStats.ext_slab_pages;
    uint32_t free_slabs = (local < gZpMaxSlabs ? gZpMaxSlabs - local : 0u) + gExtFreeCount;
    uint32_t comp = gZpStats.stored_pages - gZpStats.zero_pages;
    uint32_t ratio16 = gZpStats.slab_pages ? (comp * 16u) / gZpStats.slab_pages : 16u;
    if (ratio16 < 16u) ratio16 = 16u;
    uint32_t cap = (free_slabs * ratio16) / 16u;
    uint32_t ent = ZENTRY_MAX > gZpStats.stored_pages ? ZENTRY_MAX - gZpStats.stored_pages : 0u;
    dp_pages_free = cap < ent ? cap : ent;
}

static vm_page_t zslab_free_handle(uint32_t handle)
{''')
rep('''                    gZpStats.pageouts++;
                    stored = TRUE;''', '''                    gZpStats.pageouts++;
                    stored = TRUE;
                    nvm_realcap_update();''')
rep('''        rel_page = zslab_free_handle(handle);
        if (decomp_rc == 4096)
            gZpStats.pageins++;''', '''        rel_page = zslab_free_handle(handle);
        if (decomp_rc == 4096)
            gZpStats.pageins++;
        nvm_realcap_update();''')
rep('''    extern unsigned int dp_pages_free;
    dp_pages_free = ZENTRY_MAX;
''', '''    extern unsigned int dp_pages_free;
    dp_pages_free = ZENTRY_MAX;
    PE_parse_boot_argn("nvm_samefill", &gNvmSameFill, sizeof(gNvmSameFill));
    PE_parse_boot_argn("nvm_realcap", &gNvmRealCap, sizeof(gNvmRealCap));
    if (gNvmSameFill) {
        gSameFill = (uint32_t *)kalloc(ZENTRY_MAX * sizeof(uint32_t));
        if (!gSameFill) gNvmSameFill = 0u;
    }
    nvm_realcap_update();
    kprintf("[NVM-0004] samefill=%u realcap=%u dp_pages_free=%u\\n", gNvmSameFill, gNvmRealCap, dp_pages_free);
''')
open(p, "w").write(s)
print("0004 applied")
