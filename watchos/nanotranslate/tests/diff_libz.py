#!/usr/bin/env python3
"""Differential test: watchOS 2.2.2 libz adler32/crc32, original (Cortex-A7) vs
NanoTranslate (ARM1176). usage: diff_libz.py CACHE build/libz.json"""
import json, os, random, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
from unicorn import arm_const as U
from nt.macho import DyldCache
from nt.difftest import Machine, load_manifest, SLIDE

cache = DyldCache(sys.argv[1])
man = json.load(open(sys.argv[2]))
stubs, blob, base = load_manifest(man)
fn = {f.get("name"): f["addr"] + SLIDE for f in man["functions"] if f.get("name")}

ref = Machine(cache.read, U.UC_CPU_ARM_CORTEX_A7, count=True)
nt = Machine(cache.read, U.UC_CPU_ARM_1176, stubs=stubs, blob=blob, blob_base=base, count=True)

rnd = random.Random(1)
lens = [0, 1, 2, 3, 7, 15, 16, 17, 31, 32, 33, 100, 255, 256, 1000, 3800, 5552, 5553, 6000, 11104, 20000]
fails = 0
total = 0
ic_ref = ic_nt = 0
for name in ("_adler32", "_crc32"):
    for L in lens:
        data = bytes(rnd.getrandbits(8) for _ in range(L))
        init = rnd.getrandbits(32) if name == "_crc32" else rnd.choice([1, rnd.getrandbits(32) & 0xFFF0FFF0])
        off = rnd.choice([0, 1, 2, 3])  # misaligned buffers too
        ra = ref.alloc(b"\0" * off + data) + off
        na = nt.alloc(b"\0" * off + data) + off
        r = ref.call(fn[name], (init, ra, L))
        n = nt.call(fn[name], (init, na, L))
        ic_ref += ref.insn_count
        ic_nt += nt.insn_count
        total += 1
        bad = {k: (hex(r[k]), hex(n[k])) for k in r if r[k] != n[k] and not k.startswith("D") or
               (k.startswith("D") and int(k[1:]) >= 8 and r[k] != n[k])}
        if name == "_adler32" or name == "_crc32":
            bad.pop("R1", None)  # R1 is not part of a 32-bit return value
        if bad:
            fails += 1
            print(f"FAIL {name} len={L}: {bad}")
print(f"{total - fails}/{total} passed; executed instructions ref={ic_ref:,} translated={ic_nt:,} "
      f"(x{ic_nt / max(ic_ref, 1):.2f})")
sys.exit(1 if fails else 0)
