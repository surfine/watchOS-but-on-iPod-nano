#!/usr/bin/env python3
"""Instruction-level differential test of the translator's lowerings.

Each case is a short Thumb-2 function (assembled for ARMv7-A by GNU as). It runs as
is on a Cortex-A7 model and, after NanoTranslate, on an ARM1176 model, from the same
random registers, flags and memory; R0-R12, NZCV, D0-D7 and the scratch buffer must
match. Covers lowerings that whole-library tests may not reach.

usage: fuzz_lowering.py [ROUNDS]
"""
import os, random, struct, subprocess, sys, tempfile
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
from unicorn import Uc, UcError, UC_ARCH_ARM, UC_MODE_THUMB, UC_MODE_ARM
from unicorn import arm_const as U
from nt import xlate

CODE, XBASE, BUF, STACK = 0x20000000, 0x3f000000, 0x60000000, 0x7f000000
END = 0x7ff00000
BANK = 0x61000000
CASES = {
    "movw_movt":   "movw r0, #0x1234\n movt r0, #0xabcd\n movt r1, #0x8000",
    "ubfx_sbfx":   "ubfx r0, r1, #3, #9\n sbfx r2, r3, #7, #13\n ubfx r4, r5, #0, #32",
    "bfi_bfc":     "bfi r0, r1, #4, #12\n bfc r2, #8, #8\n bfi r3, r3, #0, #31",
    "mls":         "mls r0, r1, r2, r3",
    "udiv_sdiv":   "udiv r0, r1, r2\n sdiv r3, r4, r5\n udiv r6, r6, r7\n sdiv r8, r8, r10\n udiv r11, r12, r0",
    "udiv_small":  "and r2, r2, #0xff\n udiv r0, r1, r2\n lsr r5, r5, #20\n sdiv r3, r4, r5\n lsr r7, r7, r8\n udiv r6, r6, r7\n"
                   " asr r11, r11, #28\n sdiv r10, r12, r11",
    "rbit":        "rbit r0, r1",
    "it_flags":    "cmp r0, r1\n itttt pl\n lslpl r4, r4, #1\n subpl ip, ip, #0x100000\n orrpl r4, r4, r3, lsr #31\n lslpl r3, r3, #1\n adcs r5, r5, r6",
    "it_mixed":    "cmp r0, #5\n ite hi\n addhi r1, r1, r2\n subls r1, r1, r3\n movs r2, #0\n it eq\n moveq r4, #7",
    "cbz":         "cbz r0, 1f\n add r1, r1, #1\n1: cbnz r2, 2f\n add r3, r3, #1\n2: adcs r4, r4, r4",
    "orn":         "orn r0, r1, r2\n orn r3, r4, #0xff00\n orn r5, r6, #0x12121212\n orn r7, r8, r9, lsl #3",
    "orn_imm_bad": "orn r0, r10, #0xc0000000",   # ~imm not an A32 immediate (CoreGraphics)
    "addw_subw":   "addw r0, r1, #0xfff\n subw r2, r3, #0x801",
    "imm_expand":  "add r0, r1, #0x00ab00ab\n eor r2, r3, #0xcdcdcdcd\n and r4, r5, #0xff00ff00",
    "ldrd_strd":   "ldrd r1, r2, [r9, #8]\n strd r2, r3, [r9, #16]\n ldrd r4, r6, [r9]",
    "ldrh_wide":   "ldrh r0, [r9, #300]\n strh r1, [r9, #302]\n ldrsb r2, [r9, #511]",
    "add_pc":      "add r0, pc\n add r2, pc",
    "ldrex_off":   "ldrex r0, [r9, #8]\n add r0, r0, #1\n strex r1, r0, [r9, #8]\n ldrex r2, [r9]\n strex r3, r2, [r9, #4]",
    "clz_rev":     "clz r0, r1\n rev r2, r3\n rev16 r4, r5\n revsh r6, r7",
    "tbb":         "and r0, r0, #3\n tbb [pc, r0]\ntbl_start:\n.byte (1f-tbl_start)/2, (2f-tbl_start)/2, (3f-tbl_start)/2, (4f-tbl_start)/2\ntbl_end:\n.align 1\n"
                   "1: mov r1, #1\n b 5f\n2: mov r1, #2\n b 5f\n3: mov r1, #3\n b 5f\n4: mov r1, #4\n5: nop",
    "vfp_fixed":   "vmov s0, r0\n vcvt.f32.s32 s0, s0, #8\n vmov r1, s0\n vmov.f64 d1, #1.5\n vmov r2, r3, d1\n vcvt.u32.f64 d2, d2, #4",
    "vfp_fixed64": "vmov d0, r0, r1\n vcvt.f64.s32 d0, d0, #16\n vmov d1, r2, r3\n vcvt.f64.u32 d1, d1, #3\n"
                   " vmov.f64 d2, d0\n vcvt.s32.f64 d2, d2, #2\n vmov.f64 d3, d1\n vcvt.u32.f64 d3, d3, #7",
    "d_bank":      "vmov d0, r0, r1\n vmov d1, r2, r3\n vmov d2, r4, r5\n vmov d3, r6, r7\n vmov d4, r8, r10\n"
                   " vmov d5, r11, r12\n vmov d6, r1, r0\n vmov d7, r3, r2\n"
                   " vadd.f64 d16, d0, d1\n vmul.f64 d17, d16, d2\n vsub.f64 d18, d17, d3\n vadd.f64 d19, d4, d5\n"
                   " vmul.f64 d20, d6, d7\n vadd.f64 d21, d18, d19\n vsub.f64 d22, d20, d21\n vmov.f64 d23, d22\n"
                   " vabs.f64 d24, d23\n vneg.f64 d25, d24\n vcmp.f64 d25, d16\n vmrs APSR_nzcv, fpscr\n"
                   " vmov r0, r1, d25\n vadd.f64 d0, d25, d17\n vmul.f64 d1, d18, d19\n vmov.f64 d2, d20\n"
                   " vldr d26, [r9, #8]\n vadd.f64 d3, d26, d21\n vstr d24, [r9, #32]",
    "neon_bitwise": "vmov d0, r0, r1\n vmov d1, r2, r3\n vorr d2, d0, d1\n vand d3, d0, d1\n veor d1, d1, d0\n"
                    " vbic d0, d0, d2\n vorn d3, d3, d1\n vmvn d2, d2",
    "vld1_vst1":   "vld1.8 {d0, d1}, [r9]!\n vst1.32 {d0}, [r9]\n cmp r0, r1\n it hi\n vld1hi.8 {d2, d3}, [r9]!\n"
                   " add r9, r9, #3\n vld1.8 {d1}, [r9], r2\n mov r9, r10",
    "neon_zero":   "veor d2, d2, d2\n vmov.i32 d3, #0x80\n vorr d4, d3, d3",
    # WO-04: ldrexd/strexd with a pair ARMv6K cannot encode; first two need a stacked pair
    "exd_spill":   "ldrexd r1, r2, [r9]\n strexd r0, r3, r4, [r9]\n ldrexd r6, r7, [r9]\n add r6, r6, #1\n"
                   " strexd r5, r6, r7, [r9]\n ldrexd r10, r11, [r9]\n strexd r8, ip, lr, [r9]",
    "exd_free":    "ldrexd r1, r2, [r9]\n adds r1, r1, #1\n adc r2, r2, #0\n strexd r3, r1, r2, [r9]\n"
                   " mov r4, #1\n mov r5, #2\n mov r6, #3\n mov r7, #4",
    "exd_same":    "ldrexd r3, r8, [r9]\n strexd r0, r8, r8, [r9]\n mov r10, #0\n mov r11, #0",
    # ARM-mode originals (WO-02): assembled with .arm, run in ARM state, arm=True
    "arm_basic":   {"arm": True, "src": "movw r0, #0x1234\n movt r0, #0xabcd\n ubfx r1, r2, #3, #9\n add r3, pc, r4\n"
                                        " ldrd r4, r5, [r9, #8]\n mls r6, r7, r8, r10\n strd r6, r7, [r9, #16]\n bfi r11, r12, #5, #7"},
    # WO-01: LLVM ARM jump table: add rT, pc, #4 ; ldr rO, [rI, rT] ; add pc, rO, rT ; .word offsets
    "arm_jt":      {"arm": True, "src": "and r1, r0, #3\n lsl r1, r1, #2\n add r3, pc, #4\n ldr r1, [r1, r3]\n add pc, r1, r3\n"
                                        "jt_start:\n.word 1f-jt_start, 2f-jt_start, 3f-jt_start, 4f-jt_start\njt_end:\n"
                                        "1: add r2, r2, #1\n b 5f\n2: eor r2, r2, r4\n b 5f\n3: mov r2, #3\n b 5f\n4: sub r2, r2, r5\n5: mov r3, #0"},
    # table base set up earlier (hoisted), index scaled right before the load
    "arm_jt_hoist": {"arm": True, "src": "add r5, pc, #16\n and r7, r0, #3\n movw r6, #7\n lsl r4, r7, #2\n ldr r4, [r4, r5]\n add pc, r4, r5\n"
                                         "jt_start:\n.word 1f-jt_start, 2f-jt_start, 1f-jt_start, 3f-jt_start\njt_end:\n"
                                         "1: add r2, r2, r6\n b 5f\n2: ubfx r2, r3, #4, #8\n b 5f\n3: mvn r2, r2\n5: mov r4, #0\n mov r5, #0"},
    # WO-06 NEON integer vectors (q8-q15 go through renaming or the D bank)
    "neon_vdup":   "vdup.8 d0, r1\n vdup.16 d1, r2\n vdup.32 q1, r3\n vdup.8 d4, r4\n vorr d3, d3, d4",
    "neon_vdup_lane": "vdup.16 d0, d5[3]\n vdup.8 d1, d6[6]\n vdup.16 d2, d7[0]\n vdup.8 d3, d4[1]\n"
                   " vdup.32 q2, d1[1]\n vdup.32 d1, d1[0]\n vdup.32 q1, d3[1]\n vorr d0, d0, d4",
    "neon_vmovn":  "vmovn.i16 d0, q2\n vmovn.i32 d1, q3\n vmovn.i64 d2, q1\n vmovn.i32 d3, q1",
    "neon_vmovl":  "vmovl.u8 q0, d1\n vmovl.s8 q1, d4\n vmovl.u16 q2, d5\n vmovl.s16 q3, d6\n"
                   " veor d0, d0, d4\n veor d1, d1, d5\n veor d2, d2, d6\n veor d3, d3, d7\n"
                   " vmovl.u32 q2, d7\n vmovl.s32 q3, d7\n vorr d0, d0, d4\n vorr d1, d1, d5\n veor d2, d2, d6\n veor d3, d3, d7",
    "neon_vshll":  "vshll.i32 q1, d2, #32\n vshll.u8 q0, d4, #3\n vshll.s16 q2, d5, #5\n veor d0, d0, d4\n"
                   " vshll.u32 q3, d6, #7\n veor d1, d1, d7\n vshll.s32 q2, d6, #31\n veor d2, d2, d5\n"
                   " vshll.i8 q3, d7, #8\n veor d3, d3, d6\n vshll.i16 q2, d4, #16\n vorr d0, d0, d4\n"
                   " vshll.s8 q3, d5, #1\n vorr d1, d1, d7\n vshll.u16 q2, d6, #15\n vorr d2, d2, d5",
    "neon_vneg":   "vneg.s8 d0, d4\n vneg.s16 d1, d5\n vneg.s32 q1, q3\n vneg.f32 d4, d0\n veor d0, d0, d4",
    "neon_vrev64": "vrev64.8 d0, d4\n vrev64.16 d1, d1\n vrev64.32 q1, q3\n vrev64.16 d4, d5\n vorr d2, d2, d4",
    "neon_qhigh":  "vdup.32 q8, r0\n vmovl.u8 q9, d1\n vshll.s16 q10, d2, #4\n vrev64.8 q11, q9\n vneg.s16 q12, q10\n"
                   " vmovn.i32 d26, q11\n vdup.16 q14, d26[2]\n vmovl.s8 q15, d27\n vmovn.i64 d0, q8\n"
                   " vmovn.i16 d1, q12\n vmovn.i32 d2, q14\n vmovn.i32 d3, q15\n veor d0, d0, d18\n veor d1, d1, d21\n"
                   " veor d2, d2, d23\n veor d3, d3, d29",
    # WO-06b NEON f32 vectors -> VFPv2 (inputs include subnormals, NaNs, infinities; the
    # FPSCR mode bits start random and must come back unchanged)
    "f32_vadd":    "and r11, r11, #0x03c00000\n vmsr fpscr, r11\n vadd.f32 d0, d4, d5\n vadd.f32 q1, q2, q3\n vmrs r12, fpscr\n and r12, r12, #0x03c00000",
    "f32_vsub":    "and r11, r11, #0x03c00000\n vmsr fpscr, r11\n vsub.f32 d0, d4, d5\n vsub.f32 q1, q3, q2\n vsub.f32 d1, d1, d1\n vmrs r12, fpscr\n and r12, r12, #0x03c00000",
    "f32_vmul":    "and r11, r11, #0x03c00000\n vmsr fpscr, r11\n vmul.f32 d0, d4, d5\n vmul.f32 q1, q2, q3\n vmul.f32 d1, d1, d6\n vmrs r12, fpscr\n and r12, r12, #0x03c00000",
    "f32_scalar":  "and r11, r11, #0x03c00000\n vmsr fpscr, r11\n vmul.f32 q1, q2, d2[1]\n vmul.f32 d0, d4, d7[0]\n vmul.f32 d1, d1, d1[1]\n vmrs r12, fpscr\n and r12, r12, #0x03c00000",
    "f32_vdup":    "and r11, r11, #0x03c00000\n vmsr fpscr, r11\n vdup.32 q1, d6[1]\n vdup.32 d0, r0\n vmul.f32 q1, q1, q3\n vadd.f32 d0, d0, d5\n vdup.32 d1, d4[0]\n vmrs r12, fpscr\n and r12, r12, #0x03c00000",
    # VFPv4 fused f64 multiply-add -> __nt_fma64 (needed by libm _logl); f64 special inputs
    "f64_fma":     "and r11, r11, #0x03c00000\n vmsr fpscr, r11\n vfma.f64 d0, d4, d5\n vfms.f64 d1, d6, d7\n vfnma.f64 d2, d4, d6\n vfnms.f64 d3, d5, d7\n vmrs r12, fpscr\n and r12, r12, #0x03c00000",
    "f64_fma_alias": "and r11, r11, #0x03c00000\n vmsr fpscr, r11\n vfma.f64 d0, d0, d0\n vfnms.f64 d1, d1, d4\n vmov.f64 d17, d5\n vfma.f64 d17, d2, d3\n vfms.f64 d2, d17, d17\n vmov.f64 d3, d17\n vmrs r12, fpscr\n and r12, r12, #0x03c00000",
    "f32_it":      "and r11, r11, #0x03c00000\n vmsr fpscr, r11\n cmp r5, r6\n ittt hi\n vmulhi.f32 q1, q2, d6[1]\n vaddhi.f32 d0, d4, d5\n vduphi.8 d1, d7[3]\n"
                   " it ls\n vnegls.f32 d1, d6\n vmrs r12, fpscr\n and r12, r12, #0x03c00000",
    # WO-06c
    "neon_vadd_int": "vadd.i8 d0, d4, d5\n vadd.i16 d1, d5, d6\n vadd.i32 q1, q2, q3\n vadd.i8 q2, q2, q3\n veor d2, d2, d4",
    "neon_vsub_int": "vsub.i8 d0, d4, d5\n vsub.i16 d1, d6, d7\n vsub.i32 q1, q3, q2\n vsub.i16 q2, q2, q3\n veor d3, d3, d5",
    "neon_i64":    "cmp r0, r1\n vadd.i64 d0, d4, d5\n vsub.i64 d1, d6, d7\n vadd.i64 q1, q2, q3\n it hi\n movhi r2, #1\n"
                   " vsub.i64 d2, d2, d6\n adcs r3, r3, r4",
    "neon_bitwise_q": "vand q0, q2, q3\n vorr q1, q1, q2\n veor q0, q0, q1\n vbic q1, q3, q0\n vorn q0, q0, q3\n vmvn q2, q2\n"
                   " vbsl d0, d4, d5\n vbit d1, d6, d7\n vbif d2, d4, d6\n vbsl q1, q2, q3",
    "neon_ld1_lane": "vld1.32 {d0[1]}, [r9]\n add r9, r9, #3\n vld1.16 {d1[3]}, [r9]!\n vld1.8 {d2[5]}, [r9]\n vld1.16 {d1[0]}, [r9:16]\n"
                   " vld1.8 {d3[0]}, [r9]!\n vld1.32 {d4[], d5[]}, [r9]\n vld1.16 {d6[]}, [r9]\n vld1.8 {d7[]}, [r9]!\n"
                   " veor d0, d0, d4\n veor d1, d1, d6\n veor d2, d2, d7\n vld1.32 {d3[1]}, [r9], r10\n mov r9, r10",
    "neon_st1_lane": "vst1.32 {d4[1]}, [r9:32]\n add r9, r9, #5\n vst1.16 {d5[2]}, [r9]!\n vst1.8 {d6[7]}, [r9]!\n vst1.8 {d6[0]}, [r9]\n"
                   " cmp r0, r1\n it hi\n vst1hi.32 {d7[0]}, [r9]!",
    "neon_vext":   "vext.8 d0, d4, d5, #3\n vext.32 q1, q2, q3, #1\n vext.16 d1, d1, d6, #2\n vext.8 q2, q2, q2, #9\n"
                   " vext.64 q3, q3, q1, #1\n veor d0, d0, d4\n veor d1, d1, d6",
    "neon_vtrn":   "vtrn.32 d0, d1\n vtrn.32 q1, q2\n vtrn.16 d3, d6\n vtrn.16 q0, q3\n veor d2, d2, d4\n veor d3, d3, d7",
    "neon_qhigh2": "vadd.i32 q8, q2, q3\n vext.8 q9, q8, q1, #5\n vtrn.32 q8, q9\n vbsl q10, q8, q9\n vld1.32 {d22[1]}, [r9]\n"
                   " vsub.i16 d23, d22, d17\n vand q0, q10, q11\n vorr q1, q8, q9",
    "neon_vmull":  "vmull.u8 q1, d4, d5\n vmull.s8 q0, d6, d7\n veor d0, d0, d2\n vmull.u16 q1, d5, d6\n vmull.s16 q2, d6, d7\n"
                   " veor d1, d1, d4\n vmlal.u8 q1, d4, d5\n veor d0, d0, d5",
    "neon_vmlal":  "vmlal.u8 q0, d4, d5\n vmlsl.u8 q1, d6, d7\n vmlal.s16 q2, d0, d7\n vmlsl.u16 q3, d1, d4\n"
                   " veor d0, d0, d4\n veor d1, d1, d5\n veor d2, d2, d6\n veor d3, d3, d7\n vmull.u8 q2, d4, d4\n vmlal.u8 q2, d5, d5\n veor d3, d3, d4",
    "neon_vmul_int": "vmul.i16 q1, q2, q3\n vmla.i16 d0, d4, d5\n vmls.i16 d1, d6, d7\n vmul.i32 d4, d5, d6\n vmla.i32 q1, q2, q3\n"
                   " vmls.i32 d0, d0, d7\n veor d1, d1, d4",
    "neon_vshr":   "vshr.u16 q1, q2, #8\n vshr.s16 d0, d4, #3\n vshr.u32 d1, d5, #31\n vshr.s32 q2, q3, #32\n vsra.u16 q1, q1, #8\n"
                   " vsra.s32 d0, d6, #7\n vshr.u64 d4, d6, #13\n vshr.s64 d5, d7, #40\n vshr.u16 d6, d6, #16\n vsra.u16 d1, d7, #16\n"
                   " veor d0, d0, d4\n veor d1, d1, d5\n veor d3, d3, d6",
    "neon_vshrn":  "vrshrn.i16 d0, q2, #8\n vrshrn.i16 d1, q0, #4\n vshrn.i16 d2, q3, #3\n vrshrn.i32 d3, q3, #16\n vshrn.i32 d4, q1, #1\n"
                   " vrshrn.i16 d5, q2, #1\n veor d2, d2, d4\n veor d3, d3, d5",
    "neon_vaddhn": "vaddhn.i16 d0, q2, q3\n vaddhn.i32 d1, q3, q0\n vaddhn.i16 d2, q1, q1\n vaddhn.i16 d3, q1, q2",
    "neon_bitimm": "vorr.i32 d0, #0xff000000\n vbic.i16 q1, #0xff00\n vorr.i16 d4, #0x12\n vbic.i32 d5, #0xab00\n veor d0, d0, d4\n veor d1, d1, d5",
    "neon_cg_kernel": "vorr q10, q2, q2\n vorr q11, q3, q3\n vorr q12, q1, q1\n vorr q15, q0, q0\n vmov.i16 q8, #1\n vmull.u8 q13, d4, d5\n vmul.i16 q13, q10, q13\n vmla.i16 q13, q11, q12\n"
                   " vadd.i16 d28, d26, d27\n vrshrn.i16 d29, q14, #8\n vmlal.u8 q13, d6, d29\n vsra.u16 q13, q13, #8\n"
                   " vaddhn.i16 d0, q13, q14\n vrshrn.i16 d1, q13, #4\n vshr.u16 q12, q15, #8\n vadd.i8 d2, d26, d24\n"
                   " vorr.i32 d3, #0xff000000\n vtrn.32 d2, d3",
    "f32_vmla":    "and r11, r11, #0x03c00000\n vmsr fpscr, r11\n vmla.f32 q1, q2, q3\n vmls.f32 d0, d4, d5\n vmls.f32 d1, d4, d1[0]\n vmla.f32 q2, q3, d0[1]\n veor d3, d3, d4\n vmrs r12, fpscr\n and r12, r12, #0x03c00000",
    "f32_vcvt":    "and r11, r11, #0x03c00000\n vmsr fpscr, r11\n vcvt.f32.s32 q1, q2\n vcvt.f32.u32 d0, d6\n vcvt.s32.f32 d1, d7\n vcvt.u32.f32 q2, q3\n veor d0, d0, d4\n veor d1, d1, d5\n vmrs r12, fpscr\n and r12, r12, #0x03c00000",
    "f32_vabs":    "and r11, r11, #0x03c00000\n vmsr fpscr, r11\n vabs.f32 q1, q2\n vabs.f32 d0, d0\n vneg.f32 d1, d6\n vmrs r12, fpscr\n and r12, r12, #0x03c00000",
    "f32_qhigh":   "and r11, r11, #0x03c00000\n vmsr fpscr, r11\n vadd.f32 q8, q2, q3\n vmul.f32 q9, q8, d5[1]\n vdup.32 q10, d4[0]\n vsub.f32 q11, q9, q10\n"
                   " vmul.f32 q12, q10, q8\n vadd.f32 q0, q11, q12\n vdup.32 q13, r1\n vmul.f32 q1, q13, d4[1]\n vmrs r12, fpscr\n and r12, r12, #0x03c00000",
}


F32_SPECIAL = [0x00000000, 0x80000000, 0x00000001, 0x807fffff, 0x00400000, 0x00800000, 0x80800001,
               0x0c000000, 0x8c800000, 0x1f800000, 0x7f7fffff, 0x7f800000, 0xff800000, 0x7fc00000,
               0xffc00000, 0x7fc12345, 0x7f800001, 0xffa00000, 0x3f800000, 0xbf800000]


def f32_lane(rnd):
    """Bits of one f32 lane: half special values (subnormal, zero, tiny normal whose products
    underflow, infinity, quiet/signalling NaN with payload), half random subnormal/normal."""
    x = rnd.random()
    if x < 0.5:
        return rnd.choice(F32_SPECIAL)
    if x < 0.65:
        return rnd.getrandbits(23) | (rnd.getrandbits(1) << 31)        # subnormal
    if x < 0.8:
        return (rnd.randrange(1, 40) << 23) | rnd.getrandbits(23) | (rnd.getrandbits(1) << 31)  # tiny
    return rnd.getrandbits(32)


F64_SPECIAL = [0, 1 << 63, 1, 0x000fffffffffffff, 0x8008000000000000, 0x0010000000000000, 0x7fefffffffffffff,
               0xffefffffffffffff, 0x7ff0000000000000, 0xfff0000000000000, 0x7ff8000000000000, 0xfff8000000000123,
               0x7ff0000000000001, 0xfff4000000000000, 0x3ff0000000000000, 0xbff0000000000000, 0x3ff0000000000001,
               0x3cb0000000000000, 0x2000000000000000, 0x5fe0000000000000, 0x0350000000000000]


def f64_value(rnd):
    """Bits of one double: specials (zeros, subnormals, extremes, infinities, NaNs),
    near-1 values (cancellation in a*b - c), tiny or huge exponents, or random."""
    x = rnd.random()
    if x < 0.35:
        return rnd.choice(F64_SPECIAL)
    if x < 0.55:   # 1 +- a few ulps, either sign: a*b - c cancels to a few bits
        return (rnd.getrandbits(1) << 63) | (rnd.choice((0x3fe, 0x3ff)) << 52) | rnd.choice(
            (rnd.getrandbits(4), (1 << 52) - 1 - rnd.getrandbits(4), rnd.getrandbits(52)))
    if x < 0.7:
        return (rnd.getrandbits(1) << 63) | (rnd.choice((rnd.randrange(0, 60), rnd.randrange(1990, 2047))) << 52) | rnd.getrandbits(52)
    if x < 0.8:
        return (rnd.getrandbits(1) << 63) | (rnd.randrange(480, 560) << 52) | rnd.getrandbits(52)  # products near subnormal
    return rnd.getrandbits(64)


def asm(src, arm=False):
    d = tempfile.mkdtemp()
    open(f"{d}/a.s", "w").write(".syntax unified\n" + src + "\n")
    flags = ["-mcpu=cortex-a7", "-mfpu=neon-vfpv4"] if not arm else ["-march=armv6kz", "-mfpu=vfpv2"]
    r = subprocess.run(["arm-none-eabi-as"] + flags + ["-o", f"{d}/a.o", f"{d}/a.s"], capture_output=True, text=True)
    if r.returncode:
        raise RuntimeError(r.stderr)
    subprocess.run(["arm-none-eabi-ld", "-Ttext", hex(XBASE if arm else CODE), "-e", "0", "--defsym", "NT_SLIDE=0", "-o", f"{d}/a.elf", f"{d}/a.o"],
                   check=True, capture_output=True)
    subprocess.run(["arm-none-eabi-objcopy", "-O", "binary", f"{d}/a.elf", f"{d}/a.bin"], check=True)
    syms = {}
    for line in subprocess.run(["arm-none-eabi-nm", f"{d}/a.elf"], capture_output=True, text=True).stdout.splitlines():
        v, t, n = line.split()
        syms[n] = int(v, 16)
    return open(f"{d}/a.bin", "rb").read(), syms


def machine(cpu, code, base, thumb):
    uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB if thumb else UC_MODE_ARM, cpu)
    uc.mem_map(base, 0x100000)
    uc.mem_write(base, code)
    uc.mem_map(BUF, 0x10000)
    uc.mem_map(STACK - 0x10000, 0x10000)
    uc.mem_map(END, 0x1000)
    uc.reg_write(U.UC_ARM_REG_C1_C0_2, uc.reg_read(U.UC_ARM_REG_C1_C0_2) | (0xF << 20))
    uc.reg_write(U.UC_ARM_REG_FPEXC, 0x40000000)
    uc.mem_map(BANK, 0x1000)
    uc.reg_write(U.UC_ARM_REG_CP_REG, (15, 0, 0, 13, 0, 0, 2, BANK))   # NanoTranslate D bank (TPIDRURW)
    return uc


def run(uc, entry, regs, flags, mem, dregs):
    for k in range(13):
        uc.reg_write(getattr(U, f"UC_ARM_REG_R{k}"), regs[k])
    for k in range(8):
        uc.reg_write(getattr(U, f"UC_ARM_REG_D{k}"), dregs[k])
    uc.reg_write(U.UC_ARM_REG_R9, BUF + 0x100)
    uc.reg_write(U.UC_ARM_REG_SP, STACK - 0x100)
    uc.reg_write(U.UC_ARM_REG_LR, END)
    cpsr = uc.reg_read(U.UC_ARM_REG_CPSR)
    uc.reg_write(U.UC_ARM_REG_CPSR, (cpsr & 0x0FFFFFFF) | (flags << 28))
    uc.mem_write(BUF, mem)
    uc.emu_start(entry, END, count=10000)
    st = bytes(uc.mem_read(STACK - 0x100 - 192, 192))
    out = list(struct.unpack("<13I", st[-52:]))
    nzcv = struct.unpack("<I", st[192 - 56:192 - 52])[0] >> 28
    dd = list(struct.unpack("<4Q", st[:32]))
    return out, nzcv, dd, bytes(uc.mem_read(BUF, 0x400)), uc.reg_read(U.UC_ARM_REG_SP)


def main():
    rounds = int(sys.argv[1]) if len(sys.argv) > 1 else 200
    only = set(sys.argv[2:])   # optional case names
    rnd = random.Random(7)
    ok = bad = 0
    for name, case in CASES.items():
        if only and name not in only:
            continue
        arm = isinstance(case, dict) and case.get("arm", False)
        body = case["src"] if isinstance(case, dict) else case
        # end by storing every result below sp, so all of them are live at the return
        head = ".arm\n.globl f\nf:\n" if arm else ".thumb\n.globl f\n.thumb_func\nf:\n"
        src = (f"{head} {body}\n stmdb sp, {{r0-r12}}\n mrs r0, apsr\n"
               " str r0, [sp, #-56]\n sub sp, sp, #192\n vstm sp, {d0-d3}\n add sp, sp, #192\n bx lr\n")
        try:
            code, syms = asm(src)
        except RuntimeError as e:
            print(f"SKIP {name}: original does not assemble: {str(e).strip()[:160]}")
            continue
        read = lambda a, n: code[a - CODE:a - CODE + n]
        try:
            dic = [(syms["tbl_start"], syms["tbl_end"], 2)] if "tbl_start" in syms else []
            if "jt_start" in syms:   # ARM jt32 table (data-in-code kind 4)
                dic.append((syms["jt_start"], syms["jt_end"], 4))
            fx = xlate.FunctionXlator(read, CODE, CODE + len(code), dic, None, set(), lambda a: f"F_{a:x}", arm=arm)
            out = fx.translate("F")
            xcode, xs = asm(".arm\n" + out + "\n" + xlate.RUNTIME_S, arm=True)
        except (xlate.Unsupported, RuntimeError) as e:
            print(f"FAIL {name}: not translated: {str(e).strip()[-300:]}")
            bad += 1
            continue
        a7 = machine(U.UC_CPU_ARM_CORTEX_A7, code, CODE, not arm)
        v6 = machine(U.UC_CPU_ARM_1176, xcode, XBASE, False)
        nbad = 0
        for r in range(rounds):
            special = [0, 1, 2, 0xFFFFFFFF, 0x80000000, 0x7FFFFFFF, 3, 8]
            regs = [rnd.choice(special) if rnd.random() < 0.3 else rnd.getrandbits(32) for _ in range(13)]
            flags = rnd.getrandbits(4)
            mem = bytes(rnd.getrandbits(8) for _ in range(0x400))
            dregs = [rnd.getrandbits(64) for _ in range(8)]
            if name.startswith("f64_"):
                dregs = [f64_value(rnd) for _ in range(8)]
            if name.startswith("f32_"):
                dregs = [f32_lane(rnd) | (f32_lane(rnd) << 32) for _ in range(8)]
                regs = [f32_lane(rnd) if k < 4 else regs[k] for k in range(13)]
            try:
                ra = run(a7, CODE if arm else CODE | 1, regs, flags, mem, dregs)
                rb = run(v6, xs["F"], regs, flags, mem, dregs)
            except UcError as e:
                print(f"FAIL {name}: {e}")
                nbad += 1
                break
            if ra != rb:
                diff = [f"r{k} {ra[0][k]:#x}/{rb[0][k]:#x}" for k in range(13) if ra[0][k] != rb[0][k]]
                if ra[1] != rb[1]:
                    diff.append(f"nzcv {ra[1]:x}/{rb[1]:x}")
                diff += [f"d{k}" for k in range(4) if ra[2][k] != rb[2][k]]
                if ra[3] != rb[3]:
                    diff.append("memory")
                if ra[4] != rb[4]:
                    diff.append("sp")
                print(f"FAIL {name}: in {[hex(x) for x in regs[:8]]} flags {flags:x}: {', '.join(diff)}")
                nbad += 1
                break
        if nbad:
            bad += 1
        else:
            ok += 1
            print(f"ok   {name} ({rounds} random inputs)")
    print(f"{ok} cases passed, {bad} failed")
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
