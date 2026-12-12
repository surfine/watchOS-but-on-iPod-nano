/*
 * nvm_probe_bsd.c -- NanoVM memory probe, process side and output (bsd/kern).
 * boot-arg nvmp=<seconds> turns it on (0 or absent: no thread, no cost).
 * Each sample prints:
 *   [NVMP] t=<s.ms> seq=<n> k=v ...          global page classes (sum = total)
 *   [NVMP-T] t=<s.ms> seq=<n> pid=<p> comm=<c> ap=<> apd=<> fp=<> sh=<> pss16=<>
 *   N31-ZONES: ...                            (existing zone dump)
 *   [NVMP-END] seq=<n> walk_us=<> print_us=<>
 * tools/nvmp2json.py turns these into memory-profile.jsonl / memory-attribution.csv.
 */
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/proc_internal.h>
#include <kern/thread.h>
#include <kern/sched_prim.h>
#include <kern/clock.h>
#include <kern/task.h>
#include <pexpert/pexpert.h>
#include <sys/bsdtask_info.h>
#include <sys/vnode.h>
#include <sys/vnode_internal.h>

extern pmap_t get_task_pmap(task_t t);
extern void n31_dump_top_zones(void);
extern void n31_zpager_get_stats(void *out);
void nvmp_walk(void *const *pm, uint32_t npm, uint32_t *tacc, uint32_t *g);
void nvmp_start(void);
int nvmp_unknown(int i, void **pm, uint32_t *pages, int *refcnt, int *shared, uint32_t *resident);
uint32_t nvmp_unknown_overflow(void);
uint32_t nvmp_pmap_pt(void *pm);
extern uint64_t pmap_nesting_size_min;
void nvm_ws_get(uint32_t *out14, uint64_t *req_us);
extern uint32_t nvm_ws_on, nvm_wsback;
extern int fill_procregioninfo(task_t task, uint64_t arg, struct proc_regioninfo_internal *pinfo, uintptr_t *vnodeaddr, uint32_t *vid);

#define NVMP_MAXT 96u
#define T_STRIDE  5u
#define G_N       31u
static const char *const kGName[G_N] = {
    "abi", "total", "free", "noobj", "kobj", "wired",
    "anon_priv", "anon_shared", "anon_unmapped",
    "file_priv", "file_shared", "file_unmapped",
    "anon_dirty", "file_dirty", "active", "inactive", "spec", "throttled",
    "file_clean", "kmapped", "laundry", "mapsum", "mapovf",
    "vm_free", "vm_wire", "vm_active", "vm_inactive", "vm_spec",
    "pss16_check", "walk_us", "-"
};

static uint32_t nvmp_period;          /* seconds */
static uint32_t nvmp_seq;
static char     nvmp_comm_target[MAXCOMLEN + 1];   /* nvmp_comm=<name>: region dump of this task */
static uint32_t nvmp_rdump = 6;                    /* every n-th sample */
static char     nvmp_path[MAXPATHLEN];

/* v2: region dump of one task, the way proc_pidinfo(PROC_PIDREGIONPATHINFO) / vmmap see it */
static void nvmp_region_dump(void)
{
    if (!nvmp_comm_target[0]) return;
    proc_t p = PROC_NULL, q;
    proc_list_lock();
    LIST_FOREACH(q, &allproc, p_list)
        if (q->task && strncmp(q->p_comm, nvmp_comm_target, MAXCOMLEN) == 0) { p = q; break; }
    int pid = p ? p->p_pid : -1;
    proc_list_unlock();
    if (pid < 0 || (p = proc_find(pid)) == PROC_NULL) return;
    uint64_t addr = 0;
    uint32_t n = 0, tot_res = 0;
    struct proc_regioninfo_internal pi;
    while (n < 2000u) {
        uintptr_t vn = 0; uint32_t vid = 0;
        bzero(&pi, sizeof(pi));
        if (fill_procregioninfo(p->task, addr, &pi, &vn, &vid) == 0) break;
        if (pi.pri_size == 0) break;
        n++;
        if (pi.pri_pages_resident) {
            nvmp_path[0] = 0;
            if (vn && vnode_getwithvid((vnode_t)vn, vid) == 0) {
                int len = MAXPATHLEN;
                vn_getpath((vnode_t)vn, nvmp_path, &len);
                nvmp_path[MAXPATHLEN - 1] = 0;
                vnode_put((vnode_t)vn);
            }
            tot_res += pi.pri_pages_resident;
            kprintf("[NVMP-R] seq=%u pid=%d a=0x%08x sz=%u tag=%u res=%u dirty=%u priv=%u shr=%u smode=%u prot=%u path=%s\n",
                    nvmp_seq, pid, (uint32_t)pi.pri_address, (uint32_t)(pi.pri_size >> 12), pi.pri_user_tag,
                    pi.pri_pages_resident, pi.pri_pages_dirtied, pi.pri_private_pages_resident,
                    pi.pri_shared_pages_resident, pi.pri_share_mode, pi.pri_protection, nvmp_path[0] ? nvmp_path : "-");
        }
        addr = pi.pri_address + pi.pri_size;
    }
    kprintf("[NVMP-RE] seq=%u pid=%d regions=%u res_sum=%u\n", nvmp_seq, pid, n, tot_res);
    proc_rele(p);
}
static void    *nvmp_pm[NVMP_MAXT];
static int      nvmp_pid[NVMP_MAXT];
static char     nvmp_comm[NVMP_MAXT][MAXCOMLEN + 1];
static uint32_t nvmp_tacc[NVMP_MAXT * T_STRIDE];
static uint32_t nvmp_g[G_N];

static uint64_t nvmp_now_ms(void)
{
    uint64_t ns;
    absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
    return ns / 1000000u;
}

static uint32_t nvmp_pt[NVMP_MAXT];
static void nvmp_sample(void)
{
    uint32_t npm = 0, pt_sum = 0;
    proc_t p;
    proc_list_lock();
    LIST_FOREACH(p, &allproc, p_list) {
        if (!p->task || npm >= NVMP_MAXT) continue;
        nvmp_pm[npm] = (void *)get_task_pmap(p->task);
        nvmp_pt[npm] = nvmp_pmap_pt(nvmp_pm[npm]);	/* read under proc_list_lock: the task cannot go away */
        nvmp_pid[npm] = p->p_pid;
        strlcpy(nvmp_comm[npm], p->p_comm, sizeof(nvmp_comm[npm]));
        npm++;
    }
    proc_list_unlock();

    uint64_t t = nvmp_now_ms();
    nvmp_walk(nvmp_pm, npm, nvmp_tacc, nvmp_g);
    uint64_t p0 = mach_absolute_time(), pns;

    struct { uint32_t enabled, stored, zero, comp, slabs, ext_slabs, cbytes, po, pi, incomp, objs; } z;
    n31_zpager_get_stats(&z);
    kprintf("[NVMP] t=%u.%03u seq=%u", (uint32_t)(t / 1000u), (uint32_t)(t % 1000u), nvmp_seq);
    for (uint32_t i = 0; i + 1 < G_N; i++)
        kprintf(" %s=%u", kGName[i], nvmp_g[i]);
    kprintf(" z_stored=%u z_same=%u z_slabs=%u z_ext=%u z_cbytes=%u z_po=%u z_pi=%u z_incomp=%u procs=%u\n",
            z.stored, z.zero, z.slabs, z.ext_slabs, z.cbytes, z.po, z.pi, z.incomp, npm);
    for (uint32_t i = 0; i < npm; i++) {
        uint32_t *a = &nvmp_tacc[i * T_STRIDE];
        if (!a[4]) continue;
        uint32_t pt = nvmp_pt[i];
        pt_sum += pt;
        kprintf("[NVMP-T] seq=%u pid=%d comm=%s ap=%u apd=%u fp=%u sh=%u pss16=%u pm=%p pt=%u\n",
                nvmp_seq, nvmp_pid[i], nvmp_comm[i], a[0], a[1], a[2], a[3], a[4], nvmp_pm[i], pt);
    }
    for (int k = 0; k < 8; k++) {
        void *upm; uint32_t upg, ures; int urc, ush;
        if (!nvmp_unknown(k, &upm, &upg, &urc, &ush, &ures)) break;
        uint32_t upt = nvmp_pmap_pt(upm);
        pt_sum += upt;
        kprintf("[NVMP-U] seq=%u pm=%p pages=%u refcnt=%d shared=%d resident=%u pt=%u\n", nvmp_seq, upm, upg, urc, ush, ures, upt);
    }
    kprintf("[NVMP-PT] seq=%u pt_sum=%u nestmin=0x%x\n", nvmp_seq, pt_sum, (uint32_t)pmap_nesting_size_min);
    if (nvmp_unknown_overflow()) kprintf("[NVMP-U] seq=%u overflow_pages=%u\n", nvmp_seq, nvmp_unknown_overflow());
    {
        uint32_t w[14]; uint64_t rus;
        nvm_ws_get(w, &rus);
        kprintf("[NVMP-W] seq=%u evict=%u req=%u refault=%u d256=%u d1k=%u d4k=%u d16k=%u d64k=%u dmore=%u req_us=%u"
                " active=%u rescue=%u rdeny=%u nest=%u unnest=%u wsback=%u\n",
                nvmp_seq, w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7], w[8], (uint32_t)rus,
                w[9], w[10], w[11], w[12], w[13], nvm_wsback);
    }
    n31_dump_top_zones();
    if (nvmp_rdump && nvmp_seq % nvmp_rdump == 0) nvmp_region_dump();
    absolutetime_to_nanoseconds(mach_absolute_time() - p0, &pns);
    kprintf("[NVMP-END] seq=%u walk_us=%u print_us=%u\n", nvmp_seq, nvmp_g[G_N - 2], (uint32_t)(pns / 1000u));
    nvmp_seq++;
}

static void nvmp_thread(void *param __unused, wait_result_t wr __unused)
{
    for (;;) {
        assert_wait_timeout((event_t)&nvmp_seq, THREAD_UNINT, nvmp_period * 1000u, 1000 * NSEC_PER_USEC);
        (void)thread_block(THREAD_CONTINUE_NULL);
        nvmp_sample();
    }
}

void nvmp_start(void)
{
    thread_t th = THREAD_NULL;
    {   /* NB-03 item 3 change: unnest granularity in MiB (default 128 = stock). Must run before launchd's exec. */
        uint32_t mb = 0;
        if (PE_parse_boot_argn("nvm_nestmin", &mb, sizeof(mb)) && (mb == 1 || mb == 2 || mb == 4 || mb == 8 ||
                                                                 mb == 16 || mb == 32 || mb == 64))
            pmap_nesting_size_min = (uint64_t)mb << 20;
    }
    if (!PE_parse_boot_argn("nvmp", &nvmp_period, sizeof(nvmp_period)) || nvmp_period == 0)
        return;
    PE_parse_boot_argn("nvmp_comm", nvmp_comm_target, sizeof(nvmp_comm_target));
    PE_parse_boot_argn("nvmp_rdump", &nvmp_rdump, sizeof(nvmp_rdump));
    PE_parse_boot_argn("nvm_wsback", &nvm_wsback, sizeof(nvm_wsback));
    nvm_ws_on = 1;
    if (kernel_thread_start(nvmp_thread, NULL, &th) == KERN_SUCCESS) {
        thread_deallocate(th);
        kprintf("[NVMP] probe on, period %us\n", nvmp_period);
    }
}
