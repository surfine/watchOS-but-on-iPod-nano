#!/usr/bin/env python3
"""WO-09: map the PC of every call executed in translated code back to its original
instruction with the reverse table read from the .nt file, and check it against
tools/lockstep.py and the reference run:

  1. reverse(pc) == the original address lockstep has at that point (the last
     L<orig> event at or before the call instruction);
  2. for calls that stand for an original call (not runtime-helper calls such as
     __nt_udiv), the original instruction there is a bl/blx;
  3. the sequence of taken calls, as original addresses, equals the sequence of
     taken bl/blx the reference machine executed in the original code.

Runs at the slide in NT_SLIDE (tests/run_all.sh --slide).
usage: test_revmap.py CACHE build/libc.json build/libz.json"""
import json, os, struct, subprocess, sys, tempfile
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB, CS_MODE_ARM
from unicorn import arm_const as U
from nt.macho import DyldCache
from nt.difftest import Machine, load_manifest
from nt import ntformat
from tools import lockstep

cache = DyldCache(sys.argv[1])
THUMB, ARM = Cs(CS_ARCH_ARM, CS_MODE_THUMB), Cs(CS_ARCH_ARM, CS_MODE_ARM)
ARM.detail = True
_dec = {}


def insn(read, a, thumb):
    k = (a, thumb)
    if k not in _dec:
        i = next((THUMB if thumb else ARM).disasm(read(a, 4), a, count=1), None)
        _dec[k] = i.mnemonic.split(".")[0] if i else "?"
    return _dec[k]


def is_call(mn):
    return mn in ("bl", "blx") or (mn[:3] in ("blx",) and len(mn) == 5) or (mn.startswith("bl") and len(mn) == 4
                                                                              and mn[2:] in COND)


COND = {"eq", "ne", "hs", "lo", "cs", "cc", "mi", "pl", "vs", "vc", "hi", "ls", "ge", "lt", "gt", "le"}


def cmp_routine():
    d = tempfile.mkdtemp()
    open(f"{d}/c.s", "w").write(".syntax unified\n.arm\nldr r0,[r0]\nldr r1,[r1]\ncmp r0,r1\nmvnlt r0,#0\n"
                                "movgt r0,#1\nmoveq r0,#0\nbx lr\n")
    subprocess.run(["arm-none-eabi-as", "-march=armv6kz", f"{d}/c.s", "-o", f"{d}/c.o"], check=True)
    subprocess.run(["arm-none-eabi-objcopy", "-O", "binary", f"{d}/c.o", f"{d}/c.bin"], check=True)
    return open(f"{d}/c.bin", "rb").read()


CMP = cmp_routine()
total = {"calls": 0, "helper": 0, "fail": 0}


def case(manpath, func, args=(), regs=None, mem=None):
    man = json.load(open(manpath))
    unit = ntformat.read(man["ntfile"])
    rev = unit["reverse"]
    fn = {f["name"]: f["addr"] for f in man["functions"] if f.get("name")}
    arm_fn = [(f["addr"], f["end"]) for f in man["functions"] if f.get("arm") and f.get("end")]
    stubs, blob, base = load_manifest(man)
    labels = lockstep.label_map(man)
    stub_addrs = set(a + k for a, b in stubs.items() for k in range(len(b)))
    runtime = set(man["runtime"].values())
    out = {}
    for translated in (False, True):
        m = (Machine(cache.read, U.UC_CPU_ARM_1176, stubs=stubs, blob=blob, blob_base=base) if translated
             else Machine(cache.read, U.UC_CPU_ARM_CORTEX_A7))
        sl = m.slide
        cmpa = m.alloc(CMP, 4)
        a = tuple(cmpa if x == "CMP" else (m.alloc(x, 4) if isinstance(x, bytes) else x) for x in args)
        calls = []            # (kind, pc, original address, lockstep original, helper?)
        pend = []

        def hook(uc, addr, size, ev):
            if pend:          # resolve the previous instruction: was the call taken?
                c, nxt = pend.pop()
                if addr != nxt:
                    calls.append(c)
            if translated and base <= addr < base + man["size"]:
                w = blob[addr - base:addr - base + 4]
                i = next(ARM.disasm(w, addr, count=1), None)
                if i and is_call(i.mnemonic):
                    lk = (labels.get(addr) if addr in labels else (ev[-1][0] if ev else None))
                    tgt = i.operands[0].imm if i.operands and i.operands[0].type == 2 else None
                    pend.append((("nt", addr, None, lk, tgt in runtime), addr + 4))
                return
            if addr in stub_addrs or addr >= 0x7F000000 or addr < 0x1000:
                return
            o = addr - sl
            thumb = bool(uc.reg_read(U.UC_ARM_REG_CPSR) & 0x20)
            try:
                mn = insn(cache.read, o, thumb)
            except KeyError:
                return
            if is_call(mn):
                pend.append((("orig", addr, o, o, False), addr + size))
        lockstep.run(m, translated, man, fn[func], regs or {}, labels, base, stub_addrs, hook, a)
        out[translated] = calls
    ref = [c[2] for c in out[False]]
    got, bad = [], []
    for kind, pc, o, lk, helper in out[True]:
        if kind == "orig":
            got.append(o)
            continue
        r = ntformat.lookup_reverse(rev, pc)
        ro = r[1] if r and r[2] == 0 else None
        if ro != lk:
            bad.append(f"pc {pc:#x}: reverse {ro and hex(ro)} lockstep {lk and hex(lk)}")
            continue
        if helper:
            total["helper"] += 1
            continue
        arm = any(s <= ro < e for s, e in arm_fn)
        mn = insn(cache.read, ro, not arm)
        if not is_call(mn):
            bad.append(f"pc {pc:#x} -> {ro:#x} is '{mn}', not a call")
            continue
        got.append(ro)
    if got != ref:
        k = next((k for k in range(min(len(got), len(ref))) if got[k] != ref[k]), min(len(got), len(ref)))
        bad.append(f"call sequence differs at #{k}: translated {[hex(x) for x in got[k:k + 3]]} "
                   f"ref {[hex(x) for x in ref[k:k + 3]]} (lengths {len(got)}/{len(ref)})")
    n_nt = sum(1 for c in out[True] if c[0] == "nt")
    total["calls"] += len(got)
    total["fail"] += bool(bad)
    print(f"{'FAIL' if bad else 'ok  '} {func}: {len(ref)} calls in the reference run, {len(got)} mapped back "
          f"({n_nt} from translated code)" + ("".join("\n    " + b for b in bad[:5])))


libc, libz = sys.argv[2], sys.argv[3]
vals = struct.pack("<40i", *[(k * 7919) % 1000 - 500 for k in range(40)])
arr = struct.pack("<64i", *range(-640, 640, 20))
case(libc, "_qsort", (vals, 40, 4, "CMP"))
case(libc, "_bsearch", (struct.pack("<i", 100), arr, 64, 4, "CMP"))
case(libc, "_strtol", (b"  -0x7fff1234\0", 0, 0))
case(libc, "_strtoul", (b"4294967295\0", 0, 10))
case(libc, "_atoi", (b"123456\0",))
data = bytes((k * 37) & 0xFF for k in range(3000))
case(libz, "_adler32", (1, data, len(data)))
case(libz, "_crc32", (0, data, len(data)))
print(f"reverse map: {total}")
sys.exit(1 if total["fail"] else 0)
