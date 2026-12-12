@ Raw armv7k syscall stubs for the nb06 probe (no libSystem).
@ Unix syscalls: ip = number, svc #0x80, carry set on error (r0 = errno);
@ the stubs return -errno on error. Mach traps: ip = -trapno, r0 = kr.
	.syntax unified
	.text
	.align 2
	.arm

	.globl _sys_exit
_sys_exit:
	mov	ip, #1
	svc	#0x80
1:	b	1b

	.globl _sys_write
_sys_write:
	mov	ip, #4
	svc	#0x80
	bcc	1f
	rsb	r0, r0, #0
1:	bx	lr

	.globl _sys_open
_sys_open:
	mov	ip, #5
	svc	#0x80
	bcc	1f
	rsb	r0, r0, #0
1:	bx	lr

	.globl _sys_close
_sys_close:
	mov	ip, #6
	svc	#0x80
	bcc	1f
	rsb	r0, r0, #0
1:	bx	lr

	.globl _sys_getpid
_sys_getpid:
	mov	ip, #20
	svc	#0x80
	bx	lr

	.globl _sys_fsync
_sys_fsync:
	mov	ip, #95
	svc	#0x80
	bcc	1f
	rsb	r0, r0, #0
1:	bx	lr

@ int sys_proc_info(int callnum, int pid, int flavor, uint64_t arg,
@                   void *buf, int bufsize)
@ Same shape as the 4.3.2 libsyscall stub (dyld cache 0x1a917fe4):
@ words 5..8 are on the stack and go to r4, r5, r6, r8.
	.globl _sys_proc_info
_sys_proc_info:
	mov	ip, sp
	push	{r4, r5, r6, r8}
	ldm	ip, {r4, r5, r6, r8}
	mov	ip, #0x150
	svc	#0x80
	pop	{r4, r5, r6, r8}
	bcc	1f
	rsb	r0, r0, #0
1:	bx	lr

@ kern_return_t trap43(mach_port_name_t target, int count, uint64_t *out)
@ Same shape as libsystem_kernel+0x14f0 in the 4.3.2 cache.
	.globl _trap43
_trap43:
	mvn	ip, #0x2a
	svc	#0x80
	bx	lr

@ mach_port_name_t trap50(void): thread_get_special_reply_port (trap -50).
@ Same shape as the trap -50 stub the 4.3.2 libdispatch reaches (ip = 0xffffffce).
	.globl _trap50
_trap50:
	mvn	ip, #0x31
	svc	#0x80
	bx	lr

@ mach_port_name_t sys_mach_reply_port(void) (trap -26)
	.globl _sys_mach_reply_port
_sys_mach_reply_port:
	mvn	ip, #0x19
	svc	#0x80
	bx	lr

@ mach_port_name_t sys_task_self(void) (trap -28)
	.globl _sys_task_self
_sys_task_self:
	mvn	ip, #0x1b
	svc	#0x80
	bx	lr

@ mach_msg_return_t sys_mach_msg(msg, option, send_size, rcv_size,
@                                rcv_name, timeout, notify)   (trap -31)
@ Arguments 5..7 come from the stack into r4, r5, r6 (the kernel reads
@ the saved r0..r6 as the seven argument words).
	.globl _sys_mach_msg
_sys_mach_msg:
	mov	ip, sp
	push	{r4, r5, r6, r8}
	ldm	ip, {r4, r5, r6}
	mvn	ip, #0x1e
	svc	#0x80
	pop	{r4, r5, r6, r8}
	bx	lr

@ int sys_fork(void): child gets 0, parent the child pid (kernel: r1=1 in child)
	.globl _sys_fork
_sys_fork:
	mov	ip, #2
	svc	#0x80
	bcs	2f
	cmp	r1, #0
	movne	r0, #0
	bx	lr
2:	rsb	r0, r0, #0
	bx	lr

@ int sys_wait4(int pid, int *status, int options, void *rusage)
	.globl _sys_wait4
_sys_wait4:
	mov	ip, #7
	svc	#0x80
	bcc	1f
	rsb	r0, r0, #0
1:	bx	lr

@ int sys_execve(const char *path, char **argv, char **envp)
	.globl _sys_execve
_sys_execve:
	mov	ip, #59
	svc	#0x80
	rsb	r0, r0, #0
	bx	lr

@ int sys_munmap(void *addr, u32 len)
	.globl _sys_munmap
_sys_munmap:
	mov	ip, #73
	svc	#0x80
	bcc	1f
	rsb	r0, r0, #0
1:	bx	lr

@ void *sys_mmap_anon(void *addr, u32 len, int prot, int flags)
@ fd = -1 and pos = 0. r5, r6 and r8 are all 0, so pos reads as 0 whether
@ the kernel takes it from words 5..6 or from the aligned words 6..7.
@ Returns the address, or -errno (small negative) on error.
	.globl _sys_mmap_anon
_sys_mmap_anon:
	push	{r4, r5, r6, r8}
	mvn	r4, #0
	mov	r5, #0
	mov	r6, #0
	mov	r8, #0
	mov	ip, #197
	svc	#0x80
	pop	{r4, r5, r6, r8}
	bcc	1f
	rsb	r0, r0, #0
1:	bx	lr

@ int sys_sysctl(int *name, u32 namelen, void *old, u32 *oldlenp, void *new, u32 newlen)
	.globl _sys_sysctl
_sys_sysctl:
	mov	ip, sp
	push	{r4, r5, r6, r8}
	ldm	ip, {r4, r5}
	mov	ip, #202
	svc	#0x80
	pop	{r4, r5, r6, r8}
	bcc	1f
	rsb	r0, r0, #0
1:	bx	lr

@ int sys_shared_region_check_np(u64 *start)
	.globl _sys_shared_region_check_np
_sys_shared_region_check_np:
	mov	ip, #294
	svc	#0x80
	bcc	1f
	rsb	r0, r0, #0
1:	bx	lr

@ static executable (LC_UNIXTHREAD): sp -> argc, argv[], 0, envp[]
	.globl start
start:
	ldr	r0, [sp]
	add	r1, sp, #4
	bl	_main
	bl	_sys_exit
