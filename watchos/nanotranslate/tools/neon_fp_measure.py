#!/usr/bin/env python3
"""E-12: how far NEON f32 arithmetic (Cortex-A7 model) and its lane-by-lane VFPv2
lowering (ARM1176 model) differ, with and without the FPSCR window (FZ=DN=1, RN).

NEON always uses the "standard FPSCR": flush-to-zero, default NaN, round to nearest.
VFP follows FPSCR. Inputs mix subnormals, zeros, tiny normals (products underflow),
infinities and NaNs with payloads. Each lane is compared bit for bit.

usage: neon_fp_measure.py [ROUNDS]   -> results/neon-fp-ftz.txt
"""
import collections, os, random, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, ".."))
sys.path.insert(0, os.path.join(HERE, "..", "tests"))
from unicorn import arm_const as U
from nt import xlate
import fuzz_lowering as F

FORMS = {
    "vadd.f32 q0, q1, q2": "vadd",
    "vsub.f32 q0, q1, q2": "vsub",
    "vmul.f32 q0, q1, q2": "vmul",
    "vmul.f32 q0, q1, d5[1]": "vmul_scalar",
}
MODES = {"FPSCR=0 (IEEE, RN)": 0x0, "FPSCR RMode=RZ": 0x00c00000}


def is_nan(x):
    return (x & 0x7f800000) == 0x7f800000 and x & 0x7fffff


def is_sub(x):
    return (x & 0x7f800000) == 0 and x & 0x7fffff


def build(body, fpscr_window):
    xlate.NEON_FP_FPSCR = fpscr_window
    src = (".thumb\n.globl f\n.thumb_func\nf:\n vmsr fpscr, r11\n " + body +
           "\n stmdb sp, {r0-r12}\n mrs r0, apsr\n str r0, [sp, #-56]\n sub sp, sp, #192\n vstm sp, {d0-d3}\n"
           " add sp, sp, #192\n bx lr\n")
    code, _ = F.asm(src)
    read = lambda a, n: code[a - F.CODE:a - F.CODE + n]
    fx = xlate.FunctionXlator(read, F.CODE, F.CODE + len(code), [], None, set(), lambda a: f"F_{a:x}")
    xcode, xs = F.asm(".arm\n" + fx.translate("F") + "\n" + xlate.RUNTIME_S, arm=True)
    return code, xcode, xs["F"]


def lanes(d01):
    return [d01[0] & 0xffffffff, d01[0] >> 32, d01[1] & 0xffffffff, d01[1] >> 32]


def main():
    rounds = int(sys.argv[1]) if len(sys.argv) > 1 else 3000
    lines = [f"E-12 NEON f32 vs VFPv2 lowering, {rounds} rounds x 4 lanes per form and mode", ""]
    for mname, mode in MODES.items():
        for body, short in FORMS.items():
            rnd = random.Random(10)
            code, x_plain, e_plain = build(body, False)
            _, x_win, e_win = build(body, True)
            a7 = F.machine(U.UC_CPU_ARM_CORTEX_A7, code, F.CODE, True)
            v_plain = F.machine(U.UC_CPU_ARM_1176, x_plain, F.XBASE, False)
            v_win = F.machine(U.UC_CPU_ARM_1176, x_win, F.XBASE, False)
            tot = collections.Counter()
            bad = {"plain": collections.Counter(), "window": collections.Counter()}
            example = {}
            for r in range(rounds):
                regs = [rnd.getrandbits(32) for _ in range(13)]
                regs[11] = mode
                dregs = [F.f32_lane(rnd) | (F.f32_lane(rnd) << 32) for _ in range(8)]
                ref = lanes(F.run(a7, F.CODE | 1, regs, 0, bytes(0x400), dregs)[2])
                out = {"plain": lanes(F.run(v_plain, e_plain, regs, 0, bytes(0x400), dregs)[2]),
                       "window": lanes(F.run(v_win, e_win, regs, 0, bytes(0x400), dregs)[2])}
                ina = lanes(dregs[2:4])
                inb = lanes(dregs[4:6]) if "[" not in body else [dregs[5] >> 32] * 4
                for k in range(4):
                    a, b = ina[k], inb[k]
                    if is_nan(a) or is_nan(b):
                        cls = "NaN input"
                    elif is_sub(a) or is_sub(b):
                        cls = "subnormal input"
                    elif is_sub(out["plain"][k]) or (out["plain"][k] & 0x7fffffff) == 0 and ref[k] != out["plain"][k]:
                        cls = "subnormal/underflow result"
                    else:
                        cls = "other"
                    tot[cls] += 1
                    for w in ("plain", "window"):
                        if out[w][k] != ref[k]:
                            bad[w][cls] += 1
                            example.setdefault((w, cls), f"{a:08x} {b:08x} -> NEON {ref[k]:08x} VFP {out[w][k]:08x}")
            lines.append(f"[{mname}] {body}")
            for cls in ("NaN input", "subnormal input", "subnormal/underflow result", "other"):
                n = tot[cls]
                if not n:
                    continue
                pl, wi = bad["plain"][cls], bad["window"][cls]
                ex = example.get(("plain", cls), "")
                lines.append(f"  {cls:28s} lanes {n:6d}  plain VFP differs {pl:6d} ({100 * pl / n:5.1f}%)  "
                             f"with window {wi:4d}   e.g. {ex}")
            lines.append("")
    open(os.path.join(HERE, "..", "results", "neon-fp-ftz.txt"), "w").write("\n".join(lines) + "\n")
    print("\n".join(lines))


main()
