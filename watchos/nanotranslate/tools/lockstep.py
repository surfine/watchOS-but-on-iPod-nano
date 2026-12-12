#!/usr/bin/env python3
"""Find the first original instruction whose translated execution diverges.

Runs one call on the reference machine (Cortex-A7, original code) and on the
ARM1176 machine (NanoTranslate output), records the registers at the start of
every original instruction (for translated code: at each L<orig> label), aligns
the two streams by original address and prints the first divergence in D0-D15
and in R0-R12 with the instructions just before it.

usage: lockstep.py CACHE MANIFEST FUNC [REG=VALUE ...]   e.g. _sinl D0=0x3fe0000000000000
"""
import bisect, json, os, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
from unicorn import UC_HOOK_CODE
from unicorn import arm_const as U
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB, CS_MODE_ARM
from nt.macho import DyldCache
from nt.difftest import Machine, load_manifest
from nt.trace import XMap

TLS = 0x61000000
RN = [getattr(U, f"UC_ARM_REG_R{k}") for k in range(13)]
DN = [getattr(U, f"UC_ARM_REG_D{k}") for k in range(16)]


def label_map(man):
    """NT address -> original address, from the L<orig> labels of the ELF."""
    xm = XMap(man["blob"][:-4] + ".elf")
    labels = {}
    for a, n in zip(xm.addrs, xm.names):
        if n.startswith("L") and not n.startswith("Lnt"):
            try:
                labels[a] = int(n[1:], 16)
            except ValueError:
                pass
    return labels


def run(m, translated, man, func_addr, regs, labels, base, stub_addrs, extra_hook=None, args=()):
    """One call; returns [(original address, R0-R12, D0-D15)] at the start of every
    original instruction (translated: at each L<orig> label). Original addresses are
    unslid. extra_hook(uc, addr, size, ev) also runs on every instruction, before
    that instruction's event (if any) is appended to ev."""
    ev = []
    sl = m.slide

    def hook(uc, addr, size, ud):
        if extra_hook:
            extra_hook(uc, addr, size, ev)
        if translated:
            if base <= addr < base + man["size"]:
                o = labels.get(addr)
            elif addr in stub_addrs or addr >= 0x7F000000:
                o = None
            else:
                o = addr - sl     # native original code
        else:
            o = addr - sl if addr < 0x7F000000 else None
        if o is not None:
            ev.append((o, [uc.reg_read(r) for r in RN], [uc.reg_read(d) for d in DN]))
    m.uc.mem_map(TLS, 0x10000)
    m.uc.reg_write(U.UC_ARM_REG_C13_C0_3, TLS + 0x1000)
    m.uc.reg_write(U.UC_ARM_REG_FPSCR, 0)
    m.uc.hook_add(UC_HOOK_CODE, hook)
    try:
        m.call(func_addr + sl, args, regs=dict(regs), max_insns=2_000_000)
    except RuntimeError as e:
        print(("NT" if translated else "REF"), "run:", e)
    return ev


def main():
    cache = DyldCache(sys.argv[1])
    man = json.load(open(sys.argv[2]))
    func = sys.argv[3]
    regs = {k: int(v, 0) for k, v in (a.split("=") for a in sys.argv[4:])}
    fn = {f["name"]: f["addr"] for f in man["functions"] if f.get("name")}
    stubs, blob, base = load_manifest(man)
    labels = label_map(man)
    stub_addrs = set(a + k for a, b in stubs.items() for k in range(len(b)))
    ref = run(Machine(cache.read, U.UC_CPU_ARM_CORTEX_A7), False, man, fn.get(func) or int(func, 0), regs, labels, base, stub_addrs)
    nt = run(Machine(cache.read, U.UC_CPU_ARM_1176, stubs=stubs, blob=blob, blob_base=base), True, man,
                 fn.get(func) or int(func, 0), regs, labels, base, stub_addrs)
    print(f"events: ref {len(ref)}, translated {len(nt)}")


    def dis(a):
        md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)
        for f in man["functions"]:
            if f.get("arm") and f["addr"] <= a < f.get("end", 0):
                md = Cs(CS_ARCH_ARM, CS_MODE_ARM)
        i = next(md.disasm(cache.read(a, 4), a, count=1), None)
        return f"{a:#x}  {i.mnemonic} {i.op_str}" if i else f"{a:#x}  ?"


    j = 0
    hist = []
    skipped_nt = []
    found_d = found_r = False
    for o, r, d in nt:
        j0 = j
        while j < len(ref) and ref[j][0] != o:
            j += 1
        if j == len(ref):
            # e.g. an IT-skipped instruction: QEMU fires no hook for it, a translated
            # conditional instruction does. Skip the event, keep the alignment.
            j = j0
            skipped_nt.append(o)
            continue
        _, rr, rd = ref[j]
        dd = [k for k in range(16) if d[k] != rd[k]]
        rdiff = [k for k in range(13) if r[k] != rr[k]]
        if dd and not found_d:
            found_d = True
            print(f"first D divergence before {dis(o)}:")
            for k in dd:
                print(f"    D{k}: ref {rd[k]:#018x}  nt {d[k]:#018x}")
            print("  preceding original instructions:", *[dis(h) for h in hist[-8:]], sep="\n    ")
        if rdiff and not found_r:
            found_r = True
            print(f"first R divergence before {dis(o)}: " +
                  ", ".join(f"R{k} ref {rr[k]:#x} nt {r[k]:#x}" for k in rdiff))
            print("  preceding original instructions:", *[dis(h) for h in hist[-8:]], sep="\n    ")
        if found_d and found_r:
            break
        hist.append(o)
        j += 1
    else:
        print("no divergence at aligned points")
    if skipped_nt:
        print(f"translated-only events skipped: {len(skipped_nt)} (first {', '.join(hex(a) for a in skipped_nt[:5])})")


if __name__ == "__main__":
    main()
