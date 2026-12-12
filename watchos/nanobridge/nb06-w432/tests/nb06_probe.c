/*
 * nb06_probe: in-guest contract test for two iOS 10 / watchOS 4 kernel ABIs
 * on the N31 (iPod nano 7) kernel.
 *
 *   C3  Mach trap 43  mach_generate_activity_id(target, count, uint64_t *)
 *   C1  proc_info(PROC_INFO_CALL_PIDINFO, pid, 22 = PROC_PIDREGIONPATHINFO2,
 *                 arg, buf, 1272)
 *   C7  NB06 pmap: four 1 KB L2 tables per page-table page (fork, exec,
 *       exit, munmap/remap, page-table reclaim); reads kern.nb06_*
 *   C8  NB06 shared-region pmap nesting (nb06_nest=1): the dyld cache is
 *       read through the shared tables, fork, munmap inside it (unnest)
 *   C6  Mach trap 50  thread_get_special_reply_port() and the mach_msg
 *       MACH_RCV_SYNC_WAIT check (xnu-4570 ipc_tt.c, mach_msg.c)
 *
 * Static armv7k executable, no libSystem: syscalls come from sys_armv7k.s.
 * It is installed over /usr/libexec/finish_demo_restore in a throw-away
 * image clone (launchd spawns that path once during boot) and writes one
 * line per case to /private/var/nb06-probe.txt.  The expected values come
 * from xnu-4570 (ipc_voucher.c mach_generate_activity_id, proc_info.c
 * proc_pidregionpathinfo2, bsd_vm.c fill_procregioninfo_onlymappedvnodes),
 * not from our implementation.
 */
typedef unsigned int u32;
typedef unsigned long long u64;
typedef int i32;

extern int sys_write(int fd, const void *buf, u32 n);
extern int sys_open(const char *path, int flags, int mode);
extern int sys_close(int fd);
extern int sys_getpid(void);
extern int sys_fsync(int fd);
extern int sys_proc_info(int callnum, int pid, int flavor, u64 arg, void *buf, int bufsize);
extern int trap43(u32 target, int count, u64 *out);
extern u32 trap50(void);
extern u32 sys_mach_reply_port(void);
extern u32 sys_task_self(void);
extern int sys_mach_msg(void *msg, int option, u32 send_size, u32 rcv_size,
                        u32 rcv_name, u32 timeout, u32 notify);
extern int sys_fork(void);
extern int sys_wait4(int pid, int *status, int options, void *rusage);
extern int sys_execve(const char *path, char **argv, char **envp);
extern int sys_munmap(void *addr, u32 len);
extern int sys_mmap_anon(void *addr, u32 len, int prot, int flags);
extern int sys_sysctl(int *name, u32 namelen, void *old, u32 *oldlenp, void *new, u32 newlen);
extern void sys_exit(int code);
extern int sys_shared_region_check_np(u64 *start);
extern char _mh_execute_header[] __asm__("__mh_execute_header");

#define O_WRONLY 1
#define O_CREAT  0x200
#define O_TRUNC  0x400

#define KERN_INVALID_ARGUMENT 4
#define EFAULT 14
#define EINVAL 22
#define ESRCH  3
#define ENOMEM 12

#define PROC_INFO_CALL_PIDINFO 2
#define PROC_PIDREGIONPATHINFO 8
#define PROC_PIDREGIONPATHINFO2 22
#define RPI_SIZE 1272          /* sizeof(struct proc_regionwithpathinfo), armv7k */
#define OFF_PRI_ADDRESS 80
#define OFF_PRI_SIZE    88
#define OFF_VI_TYPE     232    /* 96 + sizeof(struct vinfo_stat) */
#define OFF_VIP_PATH    248
#define VREG 1
#define SELF_PATH "/usr/libexec/finish_demo_restore"

static int out_fd = -1;
static int n_pass, n_fail;

static u32 slen(const char *s) { u32 n = 0; while (s[n]) n++; return n; }
static int sameq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static void put(const char *s) { sys_write(out_fd, s, slen(s)); }
static void puthex(u64 v)
{
	char b[19]; int i;
	b[0] = '0'; b[1] = 'x';
	for (i = 0; i < 16; i++) b[2 + i] = "0123456789abcdef"[(v >> (60 - 4 * i)) & 0xf];
	b[18] = 0;
	put(b);
}
static void putdec(i32 v)
{
	char b[12]; int i = 11; u32 u = v < 0 ? (u32)-v : (u32)v;
	b[i] = 0;
	do { b[--i] = '0' + u % 10; u /= 10; } while (u);
	if (v < 0) b[--i] = '-';
	put(b + i);
}
static void check(const char *name, int ok, const char *detail)
{
	if (ok) n_pass++; else n_fail++;
	put(ok ? "PASS " : "FAIL ");
	put(name);
	put(" ");
	put(detail);
	put("\n");
}
static u64 rd64(const unsigned char *p) { u64 v = 0; int i; for (i = 7; i >= 0; i--) v = (v << 8) | p[i]; return v; }
static u32 rd32(const unsigned char *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }
static void fill(unsigned char *p, u32 n, unsigned char c) { while (n--) *p++ = c; }

static unsigned char rbuf[RPI_SIZE + 64] __attribute__((aligned(8)));
static unsigned char rbuf8[RPI_SIZE + 64] __attribute__((aligned(8)));
static unsigned char bigbss[64 * 1024];   /* forces an anonymous zero-fill entry after __DATA */

static void test_trap43(void)
{
	u64 a1 = 0, a2 = 0, a3 = 0, a4 = 0, s = 0x5a5a5a5a5a5a5a5aULL;
	int kr;

	put("# C3 mach_generate_activity_id (trap 43)\n");
	kr = trap43(0x103, 1, &a1);
	put("  kr="); putdec(kr); put(" id="); puthex(a1); put("\n");
	check("t43.normal.count1", kr == 0 && a1 != 0, "kr==0 and id!=0");

	kr = trap43(0x103, 1, &a2);
	check("t43.normal.monotonic", kr == 0 && a2 > a1, "second id > first id");

	kr = trap43(0x103, 16, &a3);
	check("t43.edge.count16", kr == 0 && a3 > a2, "count=16 (MACH_ACTIVITY_ID_COUNT_MAX) accepted");
	kr = trap43(0x103, 1, &a4);
	put("  a3="); puthex(a3); put(" a4="); puthex(a4); put("\n");
	check("t43.edge.range_reserved", kr == 0 && a4 >= a3 + 16, "count=16 reserves 16 ids");

	kr = trap43(0, 1, &a1);
	check("t43.edge.target_ignored", kr == 0, "target=MACH_PORT_NULL still succeeds");

	s = 0x5a5a5a5a5a5a5a5aULL;
	kr = trap43(0x103, 0, &s);
	put("  count0 kr="); putdec(kr); put("\n");
	check("t43.fail.count0", kr == KERN_INVALID_ARGUMENT && s == 0x5a5a5a5a5a5a5a5aULL,
	      "count=0 -> KERN_INVALID_ARGUMENT, output untouched");
	kr = trap43(0x103, 17, &s);
	check("t43.fail.count17", kr == KERN_INVALID_ARGUMENT && s == 0x5a5a5a5a5a5a5a5aULL,
	      "count=17 -> KERN_INVALID_ARGUMENT");
	kr = trap43(0x103, -1, &s);
	check("t43.fail.count_neg", kr == KERN_INVALID_ARGUMENT, "count=-1 -> KERN_INVALID_ARGUMENT");
	kr = trap43(0x103, 1, (u64 *)0x10);
	put("  badptr kr="); putdec(kr); put("\n");
	check("t43.fail.badptr", kr == EFAULT, "unmapped pointer -> copyout error EFAULT(14)");
}

static void test_rpi2(void)
{
	int pid = sys_getpid(), r;
	u64 main_addr = (u64)(u32)&test_rpi2, text = (u64)(u32)_mh_execute_header;
	u64 addr, size;
	const char *path;

	put("# C1 proc_pidinfo PROC_PIDREGIONPATHINFO2 (22)\n");
	put("  pid="); putdec(pid); put(" text="); puthex(text); put(" fn="); puthex(main_addr); put("\n");

	fill(rbuf, sizeof rbuf, 0xee);
	r = sys_proc_info(PROC_INFO_CALL_PIDINFO, pid, PROC_PIDREGIONPATHINFO2, main_addr, rbuf, RPI_SIZE);
	addr = rd64(rbuf + OFF_PRI_ADDRESS); size = rd64(rbuf + OFF_PRI_SIZE);
	path = (const char *)rbuf + OFF_VIP_PATH;
	put("  r="); putdec(r); put(" addr="); puthex(addr); put(" size="); puthex(size);
	put(" type="); putdec((i32)rd32(rbuf + OFF_VI_TYPE)); put(" path="); put(r == RPI_SIZE ? path : "-"); put("\n");
	check("rpi2.normal.ret", r == RPI_SIZE, "returns 1272 bytes");
	check("rpi2.normal.contains", r == RPI_SIZE && addr <= main_addr && main_addr < addr + size,
	      "region contains the queried code address");
	check("rpi2.normal.path", r == RPI_SIZE && sameq(path, SELF_PATH), "vip_path is this executable");
	check("rpi2.normal.vreg", r == RPI_SIZE && rd32(rbuf + OFF_VI_TYPE) == VREG, "vi_type == VREG");
	check("rpi2.normal.no_overrun", rbuf[RPI_SIZE] == 0xee, "no write past 1272 bytes");

	fill(rbuf8, sizeof rbuf8, 0);
	r = sys_proc_info(PROC_INFO_CALL_PIDINFO, pid, PROC_PIDREGIONPATHINFO, main_addr, rbuf8, RPI_SIZE);
	check("rpi2.normal.matches_flavor8",
	      r == RPI_SIZE && rd64(rbuf8 + OFF_PRI_ADDRESS) == addr && sameq((const char *)rbuf8 + OFF_VIP_PATH, path),
	      "same region and path as flavor 8 for a vnode-backed address");

	/* Edge 1: an unmapped address below __TEXT (__PAGEZERO is not a map
	 * entry on 32-bit Darwin) -> the next entry, which is __TEXT. */
	fill(rbuf, sizeof rbuf, 0);
	r = sys_proc_info(PROC_INFO_CALL_PIDINFO, pid, PROC_PIDREGIONPATHINFO2, 0x10, rbuf, RPI_SIZE);
	addr = rd64(rbuf + OFF_PRI_ADDRESS);
	put("  low r="); putdec(r); put(" addr="); puthex(addr); put("\n");
	check("rpi2.edge.unmapped_low", r == RPI_SIZE && addr == text && sameq((const char *)rbuf + OFF_VIP_PATH, SELF_PATH),
	      "unmapped address below __TEXT -> __TEXT");

	/* Edge 2: an address inside the anonymous zero-fill tail of __DATA
	 * (bigbss).  That entry is mapped but not vnode backed: xnu-4570 skips
	 * it and returns the next vnode region (__LINKEDIT), while flavor 8
	 * reports the anonymous entry itself. */
	{
		u64 anon = (u64)(u32)&bigbss[sizeof bigbss / 2];
		bigbss[sizeof bigbss / 2] = 1;
		fill(rbuf8, sizeof rbuf8, 0);
		r = sys_proc_info(PROC_INFO_CALL_PIDINFO, pid, PROC_PIDREGIONPATHINFO, anon, rbuf8, RPI_SIZE);
		put("  anon flavor8 r="); putdec(r); put(" addr="); puthex(rd64(rbuf8 + OFF_PRI_ADDRESS));
		put(" path='"); put((const char *)rbuf8 + OFF_VIP_PATH); put("'\n");
		fill(rbuf, sizeof rbuf, 0);
		r = sys_proc_info(PROC_INFO_CALL_PIDINFO, pid, PROC_PIDREGIONPATHINFO2, anon, rbuf, RPI_SIZE);
		addr = rd64(rbuf + OFF_PRI_ADDRESS);
		put("  anon flavor22 r="); putdec(r); put(" addr="); puthex(addr); put(" path='");
		put((const char *)rbuf + OFF_VIP_PATH); put("'\n");
		check("rpi2.edge.skip_anon", r == RPI_SIZE && addr > anon && sameq((const char *)rbuf + OFF_VIP_PATH, SELF_PATH),
		      "anonymous entry skipped -> next vnode region above it");
		check("rpi2.edge.flavor8_stops_at_anon", rd64(rbuf8 + OFF_PRI_ADDRESS) <= anon && ((const char *)rbuf8)[OFF_VIP_PATH] == 0,
		      "control: flavor 8 returns the anonymous entry, no path");
	}

	/* Failure: nothing vnode-backed at or above this address. */
	fill(rbuf, sizeof rbuf, 0x77);
	r = sys_proc_info(PROC_INFO_CALL_PIDINFO, pid, PROC_PIDREGIONPATHINFO2, 0xfff00000ULL, rbuf, RPI_SIZE);
	put("  high r="); putdec(r); put("\n");
	check("rpi2.fail.no_region", r == -EINVAL && rbuf[0] == 0x77, "no vnode region above -> EINVAL, buffer untouched");

	r = sys_proc_info(PROC_INFO_CALL_PIDINFO, 99999, PROC_PIDREGIONPATHINFO2, main_addr, rbuf, RPI_SIZE);
	check("rpi2.fail.esrch", r == -ESRCH, "unknown pid -> ESRCH");

	r = sys_proc_info(PROC_INFO_CALL_PIDINFO, pid, PROC_PIDREGIONPATHINFO2, main_addr, rbuf, RPI_SIZE - 1);
	check("rpi2.fail.short_buffer", r == -ENOMEM, "buffersize 1271 -> ENOMEM");
}

/* ---- C6: thread_get_special_reply_port + MACH_RCV_SYNC_WAIT ---- */
#define MACH_SEND_MSG 1
#define MACH_RCV_MSG 2
#define MACH_SEND_TIMEOUT 0x10
#define MACH_RCV_TIMEOUT 0x100
#define MACH_RCV_SYNC_WAIT 0x4000
#define MACH_SEND_SYNC_OVERRIDE 0x100000
#define MACH_MSG_TYPE_MAKE_SEND_ONCE 21
#define MACH_RCV_INVALID_NAME 0x10004002
#define MACH_RCV_TIMED_OUT 0x10004003
#define MACH_RCV_INVALID_NOTIFY 0x10004007

struct mhdr { u32 bits, size, remote, local, voucher_or_reserved; i32 id; };
static struct { struct mhdr h; u32 body[16]; } mbuf __attribute__((aligned(8)));

/* receive-only on `name`, timeout 0 */
static int rcv0(u32 name, int extra, u32 notify)
{
	return sys_mach_msg(&mbuf, MACH_RCV_MSG | MACH_RCV_TIMEOUT | extra, 0, sizeof mbuf, name, 0, notify);
}

static void puthexw(u32 v) { puthex(v); }

static void test_srp(void)
{
	u32 self = sys_task_self(), p1, p2, rp;
	int mr;

	put("# C6 thread_get_special_reply_port (trap 50) + MACH_RCV_SYNC_WAIT\n");
	sys_fsync(out_fd);  /* the old kernel raises EXC_SYSCALL here: keep what we have */
	p1 = trap50();
	put("  task_self="); puthexw(self); put(" p1="); puthexw(p1); put("\n");
	check("srp.normal.nonnull", p1 != 0 && p1 != 0xffffffffU, "returns a port name");

	/* send one message to p1 (MAKE_SEND_ONCE from the receive right) and
	 * receive it back on p1 with MACH_RCV_SYNC_WAIT, override = task port */
	mbuf.h.bits = MACH_MSG_TYPE_MAKE_SEND_ONCE;
	mbuf.h.size = sizeof(struct mhdr);
	mbuf.h.remote = p1; mbuf.h.local = 0; mbuf.h.voucher_or_reserved = 0; mbuf.h.id = 0x4e423036;
	mr = sys_mach_msg(&mbuf, MACH_SEND_MSG | MACH_RCV_MSG | MACH_SEND_TIMEOUT | MACH_RCV_TIMEOUT | MACH_RCV_SYNC_WAIT,
	                  sizeof(struct mhdr), sizeof mbuf, p1, 0, self);
	put("  sync rpc mr="); puthexw(mr); put(" id="); puthexw(mbuf.h.id); put("\n");
	check("srp.normal.sync_wait_receive", mr == 0 && mbuf.h.id == 0x4e423036,
	      "send+receive on the bound port with RCV_SYNC_WAIT succeeds");

	mr = rcv0(p1, MACH_RCV_SYNC_WAIT, self);
	check("srp.normal.sync_wait_empty", mr == MACH_RCV_TIMED_OUT, "bound port, empty queue -> MACH_RCV_TIMED_OUT");

	mr = rcv0(p1, MACH_RCV_SYNC_WAIT, 0);
	check("srp.fail.override_null", mr == MACH_RCV_INVALID_NOTIFY, "override MACH_PORT_NULL -> MACH_RCV_INVALID_NOTIFY");
	mr = rcv0(p1, MACH_RCV_SYNC_WAIT, 0xffffffffU);
	check("srp.fail.override_dead", mr == MACH_RCV_INVALID_NOTIFY, "override MACH_PORT_DEAD -> MACH_RCV_INVALID_NOTIFY");

	rp = sys_mach_reply_port();
	mr = rcv0(rp, MACH_RCV_SYNC_WAIT, self);
	put("  reply_port="); puthexw(rp); put(" mr="); puthexw(mr); put("\n");
	check("srp.fail.not_special", mr == MACH_RCV_INVALID_NOTIFY, "ordinary port + RCV_SYNC_WAIT -> MACH_RCV_INVALID_NOTIFY");
	mr = rcv0(rp, MACH_RCV_SYNC_WAIT | MACH_SEND_SYNC_OVERRIDE, self);
	check("srp.edge.sync_override_skips", mr == MACH_RCV_TIMED_OUT, "SEND_SYNC_OVERRIDE skips the check");
	mr = rcv0(rp, 0, 0);
	check("srp.edge.plain_receive", mr == MACH_RCV_TIMED_OUT, "no RCV_SYNC_WAIT: unchanged");

	p2 = trap50();
	put("  p2="); puthexw(p2); put("\n");
	/* p1 must be a real port too: the old kernel returns garbage r0
	 * (0, then 1) after EXC_SYSCALL, which would otherwise pass. */
	check("srp.edge.rebind_new_name", p1 != 0 && p2 != 0 && p2 != p1,
	      "first and second call both return names, and they differ");
	mr = rcv0(p1, MACH_RCV_SYNC_WAIT, self);
	check("srp.edge.old_unbound", mr == MACH_RCV_INVALID_NOTIFY, "old port no longer bound");
	mr = rcv0(p1, 0, 0);
	check("srp.edge.old_name_kept", mr == MACH_RCV_TIMED_OUT, "old receive right keeps its name (not MACH_RCV_INVALID_NAME)");
	mr = rcv0(p2, MACH_RCV_SYNC_WAIT, self);
	check("srp.edge.new_bound", mr == MACH_RCV_TIMED_OUT, "new port is bound");
}

/* ---- C7: L2 page-table sharing ---------------------------------------- */
#define PROT_RW 3
#define MAP_PRIVATE 2
#define MAP_FIXED 0x10
#define MAP_ANON 0x1000
#define MB (1u << 20)
#define PT_BASE 0x0a000000u      /* 4 MB aligned, below stack and shared region */
#define PT_CROSS 0x0b300000u     /* 2 MB across the 0x0b400000 group boundary */

static int name2mib(const char *name, int *mib)
{
	int q[2] = { 0, 3 };
	u32 len = 12 * sizeof(int);
	if (sys_sysctl(q, 2, mib, &len, (void *)name, slen(name)) < 0)
		return -1;
	return (int)(len / sizeof(int));
}
static int rd_sysctl(const char *name, u32 *v)
{
	int mib[12], n = name2mib(name, mib);
	u32 len = sizeof(*v);
	if (n <= 0)
		return -1;
	return sys_sysctl(mib, n, v, &len, 0, 0);
}
static u32 self_pt(void) { u32 v = 0xffffffffu; rd_sysctl("kern.nb06_self_pt", &v); return v; }
static int map_rw(u32 addr, u32 len) { return sys_mmap_anon((void *)addr, len, PROT_RW, MAP_PRIVATE | MAP_FIXED | MAP_ANON); }
/* one word in the middle of each MB, so every MB needs its own L2 table */
static volatile u32 *mbw(u32 base, int i) { return (volatile u32 *)(base + i * MB + 0x80000 + i * 4); }
static int check4(u32 base, u32 tag)
{
	int i;
	for (i = 0; i < 4; i++)
		if (*mbw(base, i) != tag + i)
			return 0;
	return 1;
}
static void fill4(u32 base, u32 tag) { int i; for (i = 0; i < 4; i++) *mbw(base, i) = tag + i; }

/* exec'd child: fresh address space, nothing at PT_BASE until mapped */
static int pt_exec_child(void)
{
	u32 before = self_pt();
	if (map_rw(PT_BASE, 4 * MB) != (int)PT_BASE)
		return 10;
	if (*mbw(PT_BASE, 0) != 0 || *mbw(PT_BASE, 3) != 0)
		return 11;
	fill4(PT_BASE, 0x5100);
	if (!check4(PT_BASE, 0x5100))
		return 12;
	if (self_pt() - before > 4)
		return 13;
	return 42;
}

static void test_pt(void)
{
	u32 on = 0, b, a, g0, g1;
	int st, pid, r, i;

	r = rd_sysctl("kern.nb06_ptpages", &g0);
	{
		int mib[12], n = name2mib("kern.nb06_self_pt", mib), e;
		u32 v = 0xffffffffu, len = sizeof(v);
		e = n > 0 ? sys_sysctl(mib, n, &v, &len, 0, 0) : 0;
		put("INFO pt.self_pt_lookup n="); putdec(n); put(" err="); putdec(e); put(" len="); putdec((i32)len); put(" v="); putdec((i32)v); put("\n");
	}
	check("pt.sysctl_readable", r == 0 && self_pt() != 0xffffffffu && self_pt() > 0, "kern.nb06_ptpages / kern.nb06_self_pt");
	put("INFO pt.self_pt="); putdec(self_pt()); put(" global="); putdec(g0); put("\n");

	/* normal: 4 MB group, one table per MB, one page if sharing is on */
	b = self_pt();
	r = map_rw(PT_BASE, 4 * MB);
	fill4(PT_BASE, 0x1000);
	a = self_pt();
	on = (a - b == 1);
	put("INFO pt.l2share="); putdec(on); put(" group_delta="); putdec(a - b); put("\n");
	check("pt.group4_data", r == (int)PT_BASE && check4(PT_BASE, 0x1000), "4 words, one per MB, read back");
	check("pt.group4_pages", (a - b == 1) || (a - b == 4), "1 page shared, 4 unshared");

	/* edge: 2 MB across a group boundary needs two pages either way */
	b = self_pt();
	r = map_rw(PT_CROSS, 2 * MB);
	*(volatile u32 *)(PT_CROSS + 0x80000) = 0xc0;
	*(volatile u32 *)(PT_CROSS + MB + 0x80000) = 0xc1;
	a = self_pt();
	check("pt.cross_group", r == (int)PT_CROSS && a - b == 2 &&
	      *(volatile u32 *)(PT_CROSS + 0x80000) == 0xc0 && *(volatile u32 *)(PT_CROSS + MB + 0x80000) == 0xc1,
	      "two 1 MB tables in different 4 MB groups");

	/* edge: unmap and remap MB 1; the other three tables in the page keep their entries */
	b = self_pt();
	r = sys_munmap((void *)(PT_BASE + MB), MB);
	i = map_rw(PT_BASE + MB, MB);
	a = self_pt();
	check("pt.remap_middle", r == 0 && i == (int)(PT_BASE + MB) && *mbw(PT_BASE, 1) == 0 &&
	      *mbw(PT_BASE, 0) == 0x1000 && *mbw(PT_BASE, 2) == 0x1002 && *mbw(PT_BASE, 3) == 0x1003 && a == b,
	      "MB1 zero-filled, MB0/2/3 kept, no new page");
	*mbw(PT_BASE, 1) = 0x1001;

	/* failure: a fixed mapping in kernel space fails and builds no table */
	b = self_pt();
	r = map_rw(0xc0000000u, MB);
	a = self_pt();
	check("pt.kernel_va_rejected", r < 0 && r > -4096 && a == b, "mmap(MAP_FIXED, 0xc0000000) fails, no page");

	/* fork: child sees the parent's data through its own tables; COW keeps the parent's */
	pid = sys_fork();
	if (pid == 0) {
		if (!check4(PT_BASE, 0x1000))
			sys_exit(20);
		fill4(PT_BASE, 0x2000);
		if (!check4(PT_BASE, 0x2000))
			sys_exit(21);
		sys_exit(0);
	}
	st = -1;
	r = sys_wait4(pid, &st, 0, 0);
	check("pt.fork_child", pid > 0 && r == pid && st == 0, "child read 0x1000.. and wrote 0x2000..");
	check("pt.fork_parent_intact", check4(PT_BASE, 0x1000), "parent still reads 0x1000..");

	/* exec: fresh pmap in the child */
	pid = sys_fork();
	if (pid == 0) {
		char *av[3] = { (char *)SELF_PATH, (char *)"ptchild", 0 };
		char *ev[1] = { 0 };
		sys_execve(SELF_PATH, av, ev);
		sys_exit(30);
	}
	st = -1;
	r = sys_wait4(pid, &st, 0, 0);
	check("pt.exec_child", pid > 0 && r == pid && (st >> 8 & 0xff) == 42, "exec'd child mapped and checked 4 MB");
	put("INFO pt.exec_status="); puthex((u32)st); put("\n");

	/* exit: page tables of 40 children that each touch 16 MB come back */
	rd_sysctl("kern.nb06_ptpages", &g0);
	for (i = 0; i < 40; i++) {
		pid = sys_fork();
		if (pid == 0) {
			int k;
			if (map_rw(0x0c000000u, 16 * MB) != 0x0c000000)
				sys_exit(40);
			for (k = 0; k < 16; k++)
				*(volatile u32 *)(0x0c000000u + k * MB + 0x1000) = k;
			sys_exit(0);
		}
		st = -1;
		if (pid < 0 || sys_wait4(pid, &st, 0, 0) != pid || st != 0)
			break;
	}
	rd_sysctl("kern.nb06_ptpages", &g1);
	put("INFO pt.reclaim children="); putdec(i); put(" global_before="); putdec(g0); put(" after="); putdec(g1); put("\n");
	/* each child holds >= 1 L1 page + 4 (shared) or 16 tables: a leak is >= 200 pages */
	check("pt.reclaim", i == 40 && (int)(g1 - g0) < 100, "global page-table pages back within 100 after 40 children");
	check("pt.parent_after_children", check4(PT_BASE, 0x1000), "parent data intact");
	(void)on;
}

/* ---- C8: shared-region pmap nesting ------------------------------------- */
/* start of the mapped dyld cache (shared region base + slide), from
 * shared_region_check_np(); the region below the slide is not mapped */
static u32 SR_START, SR_BASE;   /* SR_BASE: SR_START rounded up to 1 MB */
#define SR_SPAN 32u              /* MB of the cache read by the tests */

static u32 sr_word(int mb) { return *(volatile u32 *)(SR_BASE + (u32)mb * MB + 0x40); }
static u32 sr_sum(int skip)
{
	u32 sum = 0;
	int i;
	for (i = 1; i <= (int)SR_SPAN; i++)
		if (i != skip)
			sum = sum * 31u + sr_word(i);
	return sum;
}

static void test_nest(void)
{
	u32 nest = 0, b, a, sum0, unnest0 = 0, unnest1 = 0, w1, w3;
	const char *magic;
	int pid, st, r, i;

	{
		u64 start = 0;
		r = sys_shared_region_check_np(&start);
		SR_START = (u32)start;
		SR_BASE = (SR_START + MB - 1) & ~(MB - 1);
		put("INFO nest.cache_start="); puthex(start); put(" r="); putdec(r); put("\n");
		if (r != 0 || SR_START < 0x1a000000u) {
			check("nest.cache_start", 0, "shared_region_check_np");
			return;
		}
	}
	rd_sysctl("kern.nb06_nest_on", &nest);
	put("INFO nest.on="); putdec((i32)nest); put("\n");
	magic = (const char *)SR_START;

	/* normal: the cache header is readable */
	check("nest.cache_magic", magic[0] == 'd' && magic[1] == 'y' && magic[2] == 'l' && magic[3] == 'd' && magic[4] == '_',
	      "dyld_ at the shared region base");

	/* normal: reading 32 MB of the cache builds no page table in a nested process */
	b = self_pt();
	sum0 = sr_sum(0);
	a = self_pt();
	put("INFO nest.read32_delta="); putdec((i32)(a - b)); put("\n");
	if (nest)
		check("nest.read_no_tables", a == b, "nested: reading the cache adds no page-table page");
	else
		check("nest.read_no_tables", a - b >= SR_SPAN / 4, "not nested: own tables for the cache (>= 1 page per 4 MB)");

	/* fork: the child reads the same bytes through its own nesting */
	pid = sys_fork();
	if (pid == 0)
		sys_exit(sr_sum(0) == sum0 ? 0 : 50);
	st = -1;
	r = sys_wait4(pid, &st, 0, 0);
	check("nest.fork_child_reads", pid > 0 && r == pid && st == 0, "child checksum of 32 MB equals the parent's");

	/* edge: replace 1 MB inside the cache (unnest); neighbours keep reading the cache */
	w1 = sr_word(1); w3 = sr_word(3);
	rd_sysctl("kern.nb06_unnest_calls", &unnest0);
	r = sys_munmap((void *)(SR_BASE + 2 * MB), MB);
	i = map_rw(SR_BASE + 2 * MB, MB);
	if (i == (int)(SR_BASE + 2 * MB)) {
		*(volatile u32 *)(SR_BASE + 2 * MB + 0x40) = 0xabcd;
	}
	rd_sysctl("kern.nb06_unnest_calls", &unnest1);
	put("INFO nest.unnest_calls="); putdec((i32)(unnest1 - unnest0)); put("\n");
	check("nest.unnest_replace", r == 0 && i == (int)(SR_BASE + 2 * MB) &&
	      *(volatile u32 *)(SR_BASE + 2 * MB + 0x40) == 0xabcd && sr_word(1) == w1 && sr_word(3) == w3, "MB 2 is private anon memory, MB 1 and 3 unchanged");
	check("nest.unnest_counted", nest ? unnest1 > unnest0 : unnest1 == unnest0,
	      "pmap_unnest ran iff the cache is nested (stock nests only 0x30000000..)");

	/* the replacement is private: a child forked now sees our value, other processes are unaffected */
	pid = sys_fork();
	if (pid == 0)
		sys_exit(*(volatile u32 *)(SR_BASE + 2 * MB + 0x40) == 0xabcd && sr_word(1) == w1 ? 0 : 51);
	st = -1;
	r = sys_wait4(pid, &st, 0, 0);
	check("nest.fork_after_unnest", pid > 0 && r == pid && st == 0, "child inherits the private MB and the nested rest");

	/* exec'd child: fresh nesting, cache magic readable (pt_exec_child checks it, exit 43) */
	pid = sys_fork();
	if (pid == 0) {
		char *av[3] = { (char *)SELF_PATH, (char *)"nestchild", 0 };
		char *ev[1] = { 0 };
		sys_execve(SELF_PATH, av, ev);
		sys_exit(30);
	}
	st = -1;
	r = sys_wait4(pid, &st, 0, 0);
	check("nest.exec_child", pid > 0 && r == pid && (st >> 8 & 0xff) == 43, "exec'd child reads the cache and MB 2 is the cache again");
}

static int nest_exec_child(void)
{
	u64 start = 0;
	const char *magic;
	u32 b, nest = 0;
	if (sys_shared_region_check_np(&start) != 0)
		return 63;
	SR_START = (u32)start;
	SR_BASE = (SR_START + MB - 1) & ~(MB - 1);
	magic = (const char *)SR_START;
	b = self_pt();
	rd_sysctl("kern.nb06_nest_on", &nest);
	if (magic[0] != 'd' || magic[1] != 'y')
		return 60;
	(void)sr_sum(0);
	if (nest && self_pt() != b)
		return 61;
	/* MB 2 was replaced only in the parent: here it must read as cache bytes, not 0xabcd */
	if (*(volatile u32 *)(SR_BASE + 2 * MB + 0x40) == 0xabcd)
		return 62;
	return 43;
}

int main(int argc, char **argv)
{
	if (argc >= 2 && sameq(argv[1], "ptchild"))
		return pt_exec_child();
	if (argc >= 2 && sameq(argv[1], "nestchild"))
		return nest_exec_child();
	out_fd = sys_open("/private/var/nb06-probe.txt", O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (out_fd < 0)
		return 2;
	put("nb06_probe v5\n");
	test_trap43();
	test_rpi2();
	test_srp();
	test_pt();
	test_nest();
	put("SUMMARY pass="); putdec(n_pass); put(" fail="); putdec(n_fail); put("\n");
	sys_fsync(out_fd);
	sys_close(out_fd);
	return n_fail ? 1 : 0;
}
