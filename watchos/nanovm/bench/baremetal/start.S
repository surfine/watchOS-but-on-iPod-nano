    .section .text.start
    .global _start
_start:
    ldr sp, =__stack_top
    /* ARMv6 unaligned support as the nano kernels run it: SCTLR.U=1, A=0 */
    mrc p15, 0, r0, c1, c0, 0
    bic r0, r0, #2
    orr r0, r0, #(1 << 22)
    mcr p15, 0, r0, c1, c0, 0
    /* enable VFP not needed (soft-float). Zero .bss */
    ldr r0, =__bss_start
    ldr r1, =__bss_end
    mov r2, #0
1:  cmp r0, r1
    strlo r2, [r0], #4
    blo 1b
    bl bm_main
    b .
