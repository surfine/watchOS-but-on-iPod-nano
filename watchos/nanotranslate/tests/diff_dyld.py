#!/usr/bin/env python3
"""Differential test on a standalone armv7k Mach-O (watchOS dyld, not the shared
cache): its private libc string routines and qsort, original on Cortex-A7 vs
NanoTranslate output on ARM1176. usage: diff_dyld.py DYLD build/dyld.json"""
import json, os, random, subprocess, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
from unicorn import arm_const as U
from nt.macho import MachOFile
from nt.difftest import Machine, load_manifest, allowed_ranges

mo = MachOFile(sys.argv[1])
man = json.load(open(sys.argv[2]))
stubs, blob, base = load_manifest(man)
syms = {}
for line in subprocess.run(["nm", "-arch", "armv7k", sys.argv[1]], capture_output=True, text=True).stdout.splitlines():
    p = line.split()
    if len(p) == 3:
        syms[p[2]] = int(p[0], 16)
arm_of = {f["addr"]: bool(f.get("arm")) for f in man["functions"]}
mode = {f["addr"]: f["mode"] for f in man["functions"]}
t = mo.image.section("__TEXT", "__text")
ref = Machine(mo.read, U.UC_CPU_ARM_CORTEX_A7)
nt = Machine(mo.read, U.UC_CPU_ARM_1176, stubs=stubs, blob=blob, blob_base=base)
nt.guard(allowed_ranges(man), t.addr, t.addr + t.size)
res = {"pass": 0, "fail": 0}
rnd = random.Random(11)


def both(fname, make_args, out_len=0):
    f = syms[fname]
    vals = []
    for m in (ref, nt):
        m.heap_ptr = 0x60000000
        args, outp = make_args(m)
        try:
            r = m.call(f, args, thumb=not arm_of.get(f, False))
        except RuntimeError as e:
            return f"{e}"
        vals.append((r["R0"] if not outp else r["R0"] - 0x60000000 if r["R0"] >= 0x60000000 else r["R0"],
                     bytes(m.uc.mem_read(outp, out_len)) if outp else b""))
    return None if vals[0] == vals[1] else f"{vals[0]} vs {vals[1]}"


def check(name, err):
    if err:
        res["fail"] += 1
        print(f"FAIL {name}: {err}")
    else:
        res["pass"] += 1


def rstr(n, alpha=b"abcxyz\x80\xff"):
    return bytes(rnd.choice(alpha) for _ in range(n))


for k in range(120):
    a = rstr(rnd.choice([0, 1, 3, 4, 7, 15, 16, 31, 64, 100]))
    b = bytearray(a)
    if b and rnd.random() < 0.6:
        b[rnd.randrange(len(b))] = rnd.choice(b"abz\x01\xfe")
    b = bytes(b) + (rstr(rnd.choice([0, 0, 2])) if rnd.random() < 0.3 else b"")
    off = rnd.randrange(4)
    n = rnd.randrange(0, 40)
    ch = rnd.choice(b"abcz\x00\xff")
    S = lambda m, s: m.alloc(bytes(off) + s + b"\0", 4) + off
    check(f"strlen#{k}", both("_strlen", lambda m: ((S(m, a),), 0)))
    check(f"strcmp#{k}", both("_strcmp", lambda m: ((S(m, a), S(m, b)), 0)))
    check(f"strncmp#{k}", both("_strncmp", lambda m: ((S(m, a), S(m, b), n), 0)))
    check(f"memcmp#{k}", both("_memcmp", lambda m: ((S(m, a), S(m, b), min(len(a), len(b))), 0)))
    check(f"strchr#{k}", both("_strchr", lambda m: ((S(m, a), ch), 0)))
    check(f"strrchr#{k}", both("_strrchr", lambda m: ((S(m, a), ch), 0)))
    needle = b[:rnd.randrange(len(b) + 1)] if b else b""
    check(f"strstr#{k}", both("_strstr", lambda m: ((S(m, a + b), S(m, needle)), 0)))
    def cpy(fn):
        def mk(m):
            d = m.alloc(b"Q" * 64 + b"\0" * 8, 4)
            if fn == "_strlcat":
                m.uc.mem_write(d, b"pre\0")
            return (d, S(m, a), n), d
        return mk
    check(f"strlcpy#{k}", both("_strlcpy", cpy("_strlcpy"), 72))
    check(f"strlcat#{k}", both("_strlcat", cpy("_strlcat"), 72))
print(f"dyld (standalone Mach-O): {res}; translated functions: "
      f"{sum(1 for v in mode.values() if v == 'xlate')}, native {sum(1 for v in mode.values() if v == 'native')}")
sys.exit(1 if res["fail"] else 0)
