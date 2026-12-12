/* memprobe: one-shot memory census for experiment A (E-14). NOT installed or run yet.
 * Meant to be called from the existing compositor shim (libn31ui, loaded into Carousel)
 * at two moments: watch face shown, and an app attached. Prints [N31-MEM] lines to
 * stdout; that the shim's stdout reaches the serial log is an assumption to check first.
 *
 * Chosen to match what THIS kernel (nano7-watchos/src/xnu, iOS 6-era base) implements,
 * checked in the source on 2026-12-12:
 *  - proc_pid_rusage / ri_phys_footprint (what Apple's `footprint` tool and jetsam use)
 *    do NOT exist here (no RUSAGE_INFO_V2, no phys_footprint in bsd/ or osfmk/).
 *  - host_statistics(HOST_VM_INFO) exists (osfmk/kern/host.c:482). The vm_statistics of
 *    this base has no internal/external/compressor counts, so system totals only give
 *    free/active/inactive/wire/speculative/purgeable. The kernel's own [N31-HB] line
 *    already prints the same counters plus the LZ4 pager, so this part is a cross-check.
 *  - proc_pidinfo(PROC_PIDREGIONPATHINFO) exists (bsd/kern/proc_info.c:1192) and gives,
 *    per VM region: pages_resident, pages_dirtied, share_mode, private/shared resident
 *    pages and the backing vnode path. This is the same per-region walk `vmmap` does.
 *    Classification used:
 *      file   = region has a vnode path (mapped file: can be dropped and re-read)
 *      cache  = region inside the shared region 0x20000000-0x40000000 (dyld shared cache)
 *      anon   = everything else (heap, stacks, malloc zones, IOSurface/ngl buffers)
 *    dirty is reported as pages_dirtied for anon and for COW-private file pages.
 *  - proc_security_policy (bsd/kern/proc_info.c:1742) needs same uid or root: Carousel
 *    runs as mobile, so root daemons return EPERM and are printed as "denied". The
 *    kernel's N31-PROCS line (bsd/kern/bsd_init.c:1167) still gives their resident total.
 *
 * Prior art: vm_stat (host_statistics), vmmap/footprint (region walk, phys_footprint),
 * Jonathan Levin's procexp (proc_pidinfo region flavors). No new mechanism is invented.
 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <mach/mach.h>
#include <mach/mach_host.h>
#include <mach/vm_statistics.h>

/* not in the watchOS SDK headers; libsystem_kernel exports, same ABI as macOS */
extern int proc_listallpids(void *buffer, int buffersize);
extern int proc_name(int pid, void *buffer, uint32_t buffersize);
extern int proc_pidinfo(int pid, int flavor, uint64_t arg, void *buffer, int buffersize);

#define PROC_PIDREGIONPATHINFO 8
#define PROC_REGION_SHARED 2
/* layout from nano7-watchos/src/xnu/bsd/sys/proc_info.h:169; sizes checked with the
 * macOS header (regioninfo 96 bytes, path at offset 248, struct 1272 bytes) */
struct n31_regioninfo {
    uint32_t prot, maxprot, inherit, flags;
    uint64_t offset;
    uint32_t behavior, user_wired, user_tag, pages_resident, shared_now_private,
             swapped_out, pages_dirtied, ref_count, shadow_depth, share_mode,
             private_resident, shared_resident, obj_id, depth;
    uint64_t address, size;
};
struct n31_regionpath {
    struct n31_regioninfo ri;
    uint8_t vi[248 - 96];
    char path[1024];
};

void n31_memprobe(const char *when)
{
    vm_statistics_data_t vs;
    mach_msg_type_number_t cnt = HOST_VM_INFO_COUNT;
    if (host_statistics(mach_host_self(), HOST_VM_INFO, (host_info_t)&vs, &cnt) == KERN_SUCCESS)
        printf("[N31-MEM] %s sys free=%u active=%u inactive=%u wire=%u speculative=%u purgeable=%u\n",
               when, vs.free_count, vs.active_count, vs.inactive_count, vs.wire_count,
               vs.speculative_count, vs.purgeable_count);

    static int pids[512];
    int n = proc_listallpids(pids, sizeof(pids)) ;
    for (int i = 0; i < n && i < 512; i++) {
        char name[64] = "?";
        proc_name(pids[i], name, sizeof(name));
        uint64_t addr = 0;
        uint32_t file = 0, cache = 0, anon = 0, anon_dirty = 0, file_dirty = 0, cache_dirty = 0;
        int regions = 0, denied = 0;
        static struct n31_regionpath rp;
        for (;;) {
            memset(&rp, 0, sizeof(rp));
            int r = proc_pidinfo(pids[i], PROC_PIDREGIONPATHINFO, addr, &rp, sizeof(rp));
            if (r <= 0) { denied = (regions == 0); break; }
            regions++;
            uint64_t a = rp.ri.address;
            uint32_t res = rp.ri.pages_resident, dirt = rp.ri.pages_dirtied;
            if (a >= 0x20000000u && a < 0x40000000u) { cache += res; cache_dirty += dirt; }
            else if (rp.path[0]) { file += res; file_dirty += dirt; }
            else { anon += res; anon_dirty += dirt; }
            addr = a + rp.ri.size;
            if (rp.ri.size == 0 || regions > 100000) break;
        }
        if (denied)
            printf("[N31-MEM] %s proc %s(%d) denied\n", when, name, pids[i]);
        else
            printf("[N31-MEM] %s proc %s(%d) regions=%d anon=%u anon_dirty=%u file=%u file_dirty=%u "
                   "cache=%u cache_dirty=%u\n", when, name, pids[i], regions, anon, anon_dirty,
                   file, file_dirty, cache, cache_dirty);
    }
    fflush(stdout);
}
