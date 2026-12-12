#!/usr/bin/env python3
"""Differential test of the memmove / memset replacements against the originals
(watchOS 2.2.2 libsystem_platform, Thumb-2 + NEON): sizes 0-4096, both buffers
misaligned 0-7 bytes, memmove overlapping in both directions.
usage: diff_platform.py CACHE build/platform.json"""
import json, os, random, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
from unicorn import arm_const as U
from nt.macho import DyldCache
from nt.difftest import Machine, load_manifest, allowed_ranges, stub_sections, SLIDE

cache = DyldCache(sys.argv[1])
man = json.load(open(sys.argv[2]))
stubs, blob, base = load_manifest(man)
fn = {f["name"]: f["addr"] + SLIDE for f in man["functions"] if f.get("name")}
arm = {f["addr"] + SLIDE: bool(f.get("arm")) for f in man["functions"]}
ref = Machine(cache.read, U.UC_CPU_ARM_CORTEX_A7)
nt = Machine(cache.read, U.UC_CPU_ARM_1176, stubs=stubs, blob=blob, blob_base=base)
lo, sz = cache.maps[0][0] + SLIDE, cache.maps[0][1]
nt.guard(allowed_ranges(man, stub_sections(cache)), lo, lo + sz)
rnd = random.Random(5)
res = {"pass": 0, "fail": 0}
ARENA = 0x60100000
SIZES = [0, 1, 2, 3, 4, 5, 7, 8, 15, 16, 17, 31, 32, 33, 63, 64, 65, 127, 128, 255, 256, 1000, 4096]
for k in range(400):
    n = rnd.choice(SIZES) if k % 3 else rnd.randrange(0, 600)
    kind = rnd.choice(["memmove", "memmove", "overlap_fwd", "overlap_back", "memset"])
    so, do = rnd.randrange(8), rnd.randrange(8)
    init = bytes(rnd.getrandbits(8) for _ in range(2 * 4096 + 64))
    if kind == "memset":
        f, args = fn["__platform_memset$VARIANT$Swift"], (ARENA + do, rnd.choice([0, 0x41, 0xff, 0x1234]), n)
    else:
        src = ARENA + 64 + so
        dst = {"memmove": ARENA + 4096 + 64 + do, "overlap_fwd": src + rnd.randrange(1, max(2, n + 1)),
               "overlap_back": src - rnd.randrange(1, 64)}[kind]
        f, args = fn["__platform_memmove"], (dst, src, n)
    out = []
    for m in (ref, nt):
        m.uc.mem_write(ARENA, init)
        try:
            r = m.call(f, args, thumb=not arm[f])
        except RuntimeError as e:
            out.append(str(e))
            continue
        out.append((r["R0"], bytes(m.uc.mem_read(ARENA, len(init)))))
    if out[0] == out[1]:
        res["pass"] += 1
    else:
        res["fail"] += 1
        print(f"FAIL {kind} n={n} args={[hex(a) for a in args]}: "
              f"{out[0] if isinstance(out[0], str) else 'ret ' + hex(out[0][0])} / "
              f"{out[1] if isinstance(out[1], str) else 'ret ' + hex(out[1][0])}")
print(f"libsystem_platform memmove/memset (replacements): {res}")
sys.exit(1 if res["fail"] else 0)
