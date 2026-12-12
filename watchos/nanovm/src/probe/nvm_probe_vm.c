/*
 * nvm_probe_vm.c -- NanoVM memory probe, physical side (osfmk/vm).
 *
 * One pass over vm_pages[] puts every managed physical page in exactly one
 * global class, so the classes add up to the managed page count. Pages that
 * user pmaps map are also attributed to tasks: a page mapped by one pmap is
 * that task's private page; a page mapped by n > 1 pmaps is counted once in
 * the "shared" class and contributes 16/n to each mapper's pss16 (PSS in
 * 1/16 pages), so the per-task numbers never double count.
 *
 * Reads are done in chunks under vm_page_queue_lock (pages cannot be freed
 * meanwhile); pv lists are read under the pmap's own LOCK_PVH. Off unless the
 * boot-arg nvmp=<seconds> is set (see nvm_probe_bsd.c).
 */
#include <mach/mach_types.h>
#include <kern/clock.h>
#include <vm/vm_page.h>
#include <vm/vm_object.h>
#include <vm/pmap.h>

#define NVMP_ABI      4u
/* global slots -- keep in sync with nvm_probe_bsd.c */
enum {
    G_ABI, G_TOTAL, G_FREE, G_NOOBJ, G_KOBJ, G_WIRED,
    G_ANON_PRIV, G_ANON_SHARED, G_ANON_UNMAPPED,
    G_FILE_PRIV, G_FILE_SHARED, G_FILE_UNMAPPED,
    G_ANON_DIRTY, G_FILE_DIRTY, G_ACTIVE, G_INACTIVE, G_SPEC, G_THROTTLED,
    G_FILE_CLEAN, G_KMAPPED, G_LAUNDRY, G_MAPSUM, G_MAPOVF,
    G_VM_FREE, G_VM_WIRE, G_VM_ACTIVE, G_VM_INACTIVE, G_VM_SPEC,
    G_PSS16_CHECK, G_WALK_US, G_N
};
#define T_STRIDE 5u   /* anon_priv, anon_priv_dirty, file_priv, shared_pages, pss16 */

extern vm_page_t    vm_pages;
extern unsigned int vm_pages_count;
extern unsigned int vm_page_free_count, vm_page_wire_count, vm_page_active_count,
                    vm_page_inactive_count, vm_page_speculative_count;
extern int n31_pmap_page_mappers(ppnum_t pn, pmap_t *out, int max);

#define NVMP_MAXMAP 8

/* v2: user pmaps seen in pv lists that are no listed task's pmap (NB-03 item 3) */
#define NVMP_UNK 8
static struct { pmap_t p; uint32_t pages; } nvmp_unk[NVMP_UNK];
static uint32_t nvmp_unk_overflow;
static void nvmp_unk_add(pmap_t p)
{
    for (int i = 0; i < NVMP_UNK; i++) {
        if (nvmp_unk[i].p == p) { nvmp_unk[i].pages++; return; }
        if (nvmp_unk[i].p == NULL) { nvmp_unk[i].p = p; nvmp_unk[i].pages = 1; return; }
    }
    nvmp_unk_overflow++;
}
/* v2.2: page-table pages of one pmap (its pm_obj: L1 growth + one page per pmap_expand) */
uint32_t nvmp_pmap_pt(void *pm);
uint32_t nvmp_pmap_pt(void *pm)
{
    pmap_t p = (pmap_t)pm;
    return (p && p->pm_obj) ? p->pm_obj->resident_page_count : 0;
}
int nvmp_unknown(int i, void **pm, uint32_t *pages, int *refcnt, int *shared, uint32_t *resident);
int nvmp_unknown(int i, void **pm, uint32_t *pages, int *refcnt, int *shared, uint32_t *resident)
{
    if (i < 0 || i >= NVMP_UNK || nvmp_unk[i].p == NULL) return 0;
    pmap_t p = nvmp_unk[i].p;
    *pm = (void *)p; *pages = nvmp_unk[i].pages;
    *refcnt = p->pm_refcnt; *shared = (int)p->pm_shared; *resident = (uint32_t)p->pm_stats.resident_count;
    return 1;
}
uint32_t nvmp_unknown_overflow(void);
uint32_t nvmp_unknown_overflow(void) { return nvmp_unk_overflow; }

/* v2: working-set shadow table for clean file pages (NB-03 item 2). Direct-mapped, 4096 slots.
 * Evict: store hash(object, page) and the eviction sequence. File page-in: look it up. */
#define NVM_WS_SLOTS 4096u
static struct { uint32_t key, seq; } nvm_ws_tab[NVM_WS_SLOTS];
uint32_t nvm_ws_on;
struct nvm_ws_stats { uint32_t evict, req, refault, req_us_lo, hist[6]; uint64_t req_us;
                      uint32_t rescue, rdeny, nest, unnest; };
/* NB-03 item 2 change, off unless nvm_wsback=1: a clean file page that refaulted once gets one
 * second chance (reactivate instead of reclaim) while the refault share of the last 512 file
 * page-ins is >= 25%. Rescues spend tokens earned by evictions (cap 512), so at least half of the
 * reclaim decisions still free a page. */
uint32_t nvm_wsback;
static uint32_t nvm_ws_hot[NVM_WS_SLOTS];
static uint32_t nvm_ws_tokens, nvm_ws_wreq, nvm_ws_wref, nvm_ws_active;
static struct nvm_ws_stats nvm_ws;
static inline uint32_t nvm_ws_key(const void *o, uint64_t off)
{
    uint32_t h = (uint32_t)(uintptr_t)o * 2654435761u ^ (uint32_t)(off >> 12) * 2246822519u;
    h ^= h >> 15;
    return h | 1u;
}
void nvm_ws_evict(const void *object, uint64_t offset);
void nvm_ws_evict(const void *object, uint64_t offset)
{
    if (!nvm_ws_on) return;
    uint32_t k = nvm_ws_key(object, offset);
    uint32_t i = (k >> 1) & (NVM_WS_SLOTS - 1u);
    nvm_ws_tab[i].key = k;
    nvm_ws_tab[i].seq = ++nvm_ws.evict;
    if (nvm_ws_tokens < 512u) nvm_ws_tokens++;
}
int nvm_ws_rescue(const void *object, uint64_t offset);
int nvm_ws_rescue(const void *object, uint64_t offset)
{
    if (!nvm_wsback || !nvm_ws_active) return 0;
    uint32_t k = nvm_ws_key(object, offset);
    uint32_t i = (k >> 1) & (NVM_WS_SLOTS - 1u);
    if (nvm_ws_hot[i] != k) return 0;
    if (nvm_ws_tokens == 0) { nvm_ws.rdeny++; return 0; }
    nvm_ws_tokens--;
    nvm_ws_hot[i] = 0;
    nvm_ws.rescue++;
    return 1;
}
void nvm_nest_note(void *pm);
void nvm_nest_note(void *pm) { (void)pm; nvm_ws.nest++; }
void nvm_unnest_note(void *pm, uint64_t s, uint64_t e);
void nvm_unnest_note(void *pm, uint64_t s, uint64_t e)
{
    nvm_ws.unnest++;
    if (nvm_ws_on && nvm_ws.unnest <= 400u)
        kprintf("[NVMP-N] unnest n=%u pm=%p s=0x%08x e=0x%08x\n", nvm_ws.unnest, pm, (uint32_t)s, (uint32_t)e);
}
void nvm_ws_fault(const void *object, uint64_t offset, uint64_t t0);
void nvm_ws_fault(const void *object, uint64_t offset, uint64_t t0)
{
    if (!nvm_ws_on) return;
    uint64_t ns;
    absolutetime_to_nanoseconds(mach_absolute_time() - t0, &ns);
    nvm_ws.req++;
    nvm_ws.req_us += ns / 1000u;
    uint32_t k = nvm_ws_key(object, offset);
    uint32_t i = (k >> 1) & (NVM_WS_SLOTS - 1u);
    if (nvm_ws_tab[i].key == k) {
        uint32_t d = nvm_ws.evict - nvm_ws_tab[i].seq;
        nvm_ws.refault++;
        nvm_ws.hist[d < 256u ? 0 : d < 1024u ? 1 : d < 4096u ? 2 : d < 16384u ? 3 : d < 65536u ? 4 : 5]++;
        nvm_ws_tab[i].key = 0;
        nvm_ws_hot[i] = k;
        nvm_ws_wref++;
    }
    if (++nvm_ws_wreq >= 512u) {
        nvm_ws_active = (nvm_ws_wref * 4u >= nvm_ws_wreq);
        nvm_ws_wreq = nvm_ws_wref = 0;
    }
}
void nvm_ws_get(uint32_t *out10, uint64_t *req_us);
void nvm_ws_get(uint32_t *out10, uint64_t *req_us)
{
    out10[0] = nvm_ws.evict; out10[1] = nvm_ws.req; out10[2] = nvm_ws.refault;
    for (int i = 0; i < 6; i++) out10[3 + i] = nvm_ws.hist[i];
    out10[9] = nvm_ws_active;
    out10[10] = nvm_ws.rescue; out10[11] = nvm_ws.rdeny; out10[12] = nvm_ws.nest; out10[13] = nvm_ws.unnest;
    *req_us = nvm_ws.req_us;
}

static int nvmp_task_index(void *const *pm, uint32_t npm, pmap_t p)
{
    for (uint32_t i = 0; i < npm; i++)
        if (pm[i] == (void *)p) return (int)i;
    return -1;
}

void nvmp_walk(void *const *pm, uint32_t npm, uint32_t *tacc, uint32_t *g);
void nvmp_walk(void *const *pm, uint32_t npm, uint32_t *tacc, uint32_t *g)
{
    uint64_t t0 = mach_absolute_time(), ns;
    for (uint32_t i = 0; i < G_N; i++) g[i] = 0;
    for (uint32_t i = 0; i < npm * T_STRIDE; i++) tacc[i] = 0;
    g[G_ABI] = NVMP_ABI;
    g[G_TOTAL] = vm_pages_count;
    for (int k = 0; k < NVMP_UNK; k++) { nvmp_unk[k].p = NULL; nvmp_unk[k].pages = 0; }
    nvmp_unk_overflow = 0;

    pmap_t mp[NVMP_MAXMAP];
    for (unsigned int base = 0; base < vm_pages_count; base += 256u) {
        unsigned int end = base + 256u < vm_pages_count ? base + 256u : vm_pages_count;
        vm_page_lock_queues();
        for (unsigned int i = base; i < end; i++) {
            vm_page_t m = &vm_pages[i];
            if (m->free) { g[G_FREE]++; continue; }
            vm_object_t o = m->object;
            if (o == VM_OBJECT_NULL) { g[G_NOOBJ]++; continue; }
            if (o == kernel_object) { g[G_KOBJ]++; continue; }

            boolean_t anon = o->internal ? TRUE : FALSE;
            boolean_t dirty = (m->dirty || (m->pmapped && pmap_is_modified(m->phys_page))) ? TRUE : FALSE;
            int n = m->pmapped ? n31_pmap_page_mappers(m->phys_page, mp, NVMP_MAXMAP) : 0;
            int u = 0, kmap = 0;
            pmap_t up[NVMP_MAXMAP];
            for (int k = 0; k < n && k < NVMP_MAXMAP; k++) {
                if (mp[k] == kernel_pmap) kmap = 1;
                else up[u++] = mp[k];
            }
            if (n > NVMP_MAXMAP) g[G_MAPOVF]++;
            if (kmap) g[G_KMAPPED]++;
            g[G_MAPSUM] += (uint32_t)u;

            if (m->active) g[G_ACTIVE]++;
            else if (m->inactive) g[G_INACTIVE]++;
            else if (m->speculative) g[G_SPEC]++;
            else if (m->throttled) g[G_THROTTLED]++;
            if (m->laundry || m->pageout_queue) g[G_LAUNDRY]++;
            if (dirty) g[anon ? G_ANON_DIRTY : G_FILE_DIRTY]++;

            if (m->wire_count) g[G_WIRED]++;
            else if (anon) g[u == 0 ? G_ANON_UNMAPPED : u == 1 ? G_ANON_PRIV : G_ANON_SHARED]++;
            else {
                g[u == 0 ? G_FILE_UNMAPPED : u == 1 ? G_FILE_PRIV : G_FILE_SHARED]++;
                if (!dirty && !m->laundry && !m->busy) g[G_FILE_CLEAN]++;
            }

            for (int k = 0; k < u; k++)
                if (nvmp_task_index(pm, npm, up[k]) < 0) nvmp_unk_add(up[k]);
            if (u == 1) {
                int t = nvmp_task_index(pm, npm, up[0]);
                if (t >= 0) {
                    uint32_t *a = &tacc[(uint32_t)t * T_STRIDE];
                    if (anon) { a[0]++; if (dirty) a[1]++; } else a[2]++;
                    a[4] += 16u;
                    g[G_PSS16_CHECK] += 16u;
                }
            } else if (u > 1) {
                uint32_t share = 16u / (uint32_t)u, rem = 16u - share * (uint32_t)u;
                for (int k = 0; k < u; k++) {
                    int t = nvmp_task_index(pm, npm, up[k]);
                    if (t < 0) continue;
                    uint32_t *a = &tacc[(uint32_t)t * T_STRIDE];
                    a[3]++;
                    a[4] += share + (k == 0 ? rem : 0u);   /* page totals stay exact */
                    g[G_PSS16_CHECK] += share + (k == 0 ? rem : 0u);
                }
            }
        }
        vm_page_unlock_queues();
    }
    g[G_VM_FREE] = vm_page_free_count;
    g[G_VM_WIRE] = vm_page_wire_count;
    g[G_VM_ACTIVE] = vm_page_active_count;
    g[G_VM_INACTIVE] = vm_page_inactive_count;
    g[G_VM_SPEC] = vm_page_speculative_count;
    absolutetime_to_nanoseconds(mach_absolute_time() - t0, &ns);
    g[G_WALK_US] = (uint32_t)(ns / 1000u);
}
