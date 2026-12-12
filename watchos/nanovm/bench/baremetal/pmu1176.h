/* pmu1176.h -- ARM1176JZF-S cycle counter (CP15 c15 performance monitor).
 * ARM1176 TRM r0p7 §3.2.51: PMNC = c15,c12,0 (bit0 E enable, bit2 C reset
 * CCNT, bit3 D divide-by-64 = 0 here); CCNT = c15,c12,1. Privileged only.
 * This is NOT the ARMv7 c9 PMU; QEMU's arm1176 model does not implement it,
 * so this path is for the real nano 6 only (WO-DEV-1, awaiting a device). */
#ifndef PMU1176_H
#define PMU1176_H
#include <stdint.h>
static inline void pmu_start(void)
{
    uint32_t v = 1u | 4u;            /* enable, reset cycle counter */
    __asm__ volatile("mcr p15,0,%0,c15,c12,0" :: "r"(v));
}
static inline uint32_t pmu_ccnt(void)
{
    uint32_t v;
    __asm__ volatile("mrc p15,0,%0,c15,c12,1" : "=r"(v));
    return v;
}
/* 64-bit extension; callers read at least once per 2^32 cycles (~5 s at 800 MHz) */
static uint32_t pmu_hi, pmu_last;
static inline uint64_t pmu_cycles64(void)
{
    uint32_t c = pmu_ccnt();
    if (c < pmu_last) pmu_hi++;
    pmu_last = c;
    return ((uint64_t)pmu_hi << 32) | c;
}
#endif
