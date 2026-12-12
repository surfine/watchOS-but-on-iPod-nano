#!/usr/bin/env python3
"""Differential tests on watchOS 2.2.2 libsystem_c and libsystem_m.
usage: diff_libc_libm.py CACHE build/libc.json build/libm.json"""
import json, math, os, random, struct, subprocess, sys, tempfile
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
from unicorn import arm_const as U
from nt.macho import DyldCache
from nt.difftest import Machine, load_manifest, allowed_ranges, stub_sections, SLIDE

cache = DyldCache(sys.argv[1])
TLS = 0x61000000
STUBSECS = stub_sections(cache)
TEXT_LO, TEXT_HI = cache.maps[0][0] + SLIDE, cache.maps[0][0] + cache.maps[0][1] + SLIDE


def asm(src):
    """Assemble a tiny ARMv6 routine to bytes (test-only code: a qsort comparator)."""
    d = tempfile.mkdtemp()
    open(f"{d}/c.s", "w").write(".syntax unified\n.arm\n" + src)
    subprocess.run(["arm-none-eabi-as", "-march=armv6kz", f"{d}/c.s", "-o", f"{d}/c.o"], check=True)
    subprocess.run(["arm-none-eabi-objcopy", "-O", "binary", f"{d}/c.o", f"{d}/c.bin"], check=True)
    return open(f"{d}/c.bin", "rb").read()


CMP = asm("""
    ldr r0, [r0]
    ldr r1, [r1]
    cmp r0, r1
    mvnlt r0, #0
    movgt r0, #1
    moveq r0, #0
    bx lr
""")


def machines(manpath):
    man = json.load(open(manpath))
    stubs, blob, base = load_manifest(man)
    fn = {}
    for f in man["functions"]:
        if f.get("name"):
            fn[f["name"]] = f["addr"] + SLIDE
    ref = Machine(cache.read, U.UC_CPU_ARM_CORTEX_A7, count=True)
    nt = Machine(cache.read, U.UC_CPU_ARM_1176, stubs=stubs, blob=blob, blob_base=base, count=True)
    def describe(a):
        a -= SLIDE
        for im in cache.images():
            t = im.section("__TEXT", "__text")
            if t and t.addr <= a < t.addr + t.size:
                fs = [x for x in im.function_starts() if x <= a]
                f = fs[-1] if fs else None
                return f"{im.path.split('/')[-1]} fn {f:#x} {cache.symbols(im).get(f, '')}"
        return "?"
    nt.guard(allowed_ranges(man, STUBSECS), TEXT_LO, TEXT_HI, describe)
    for m in (ref, nt):
        m.uc.mem_map(TLS, 0x10000)
        m.uc.reg_write(U.UC_ARM_REG_C13_C0_3, TLS + 0x1000)
        m.uc.reg_write(U.UC_ARM_REG_FPSCR, 0)
        m.cmp = m.alloc(CMP, 4)
    return man, fn, ref, nt


results = {"pass": 0, "fail": 0}
icount = {}


def check(name, r, n, keys, extra_ref=b"", extra_nt=b""):
    bad = {k: (hex(r[k]), hex(n[k])) for k in keys if r[k] != n[k]}
    if extra_ref != extra_nt:
        bad["memory"] = (extra_ref[:24].hex(), extra_nt[:24].hex())
    if bad:
        results["fail"] += 1
        print(f"FAIL {name}: {bad}")
    else:
        results["pass"] += 1


SAVED = ["R4", "R5", "R6", "R7", "R8", "R9", "R10", "R11", "SP"] + [f"D{k}" for k in range(8, 16)]

# ---------------- libsystem_c ----------------
man, fn, ref, nt = machines(sys.argv[2])
rnd = random.Random(7)


def run_pair(func, argsf, keys, memf=None, label=""):
    ra, na = argsf(ref), argsf(nt)
    try:
        r = ref.call(fn[func], ra)
        n = nt.call(fn[func], na)
    except RuntimeError as e:
        results["fail"] += 1
        print(f"FAIL {func} {label}: {e}")
        return
    icount.setdefault(func, [0, 0])
    icount[func][0] += ref.insn_count
    icount[func][1] += nt.insn_count
    mr = memf(ref, ra) if memf else b""
    mn = memf(nt, na) if memf else b""
    check(f"{func} {label}", r, n, keys + SAVED, mr, mn)


for N in (0, 1, 2, 5, 7, 8, 13, 50, 300):
    vals = [rnd.randint(-2**31, 2**31 - 1) for _ in range(N)]
    data = struct.pack(f"<{N}i", *vals)
    for sorter in ("_qsort",):  # heapsort needs an initialised malloc zone (libSystem init)
        holder = {}
        def args(m, data=data, N=N):
            a = m.alloc(data or b"\0", 4)
            holder[id(m)] = a
            return (a, N, 4, m.cmp)
        def mem(m, a, N=N):
            return m.read(a[0], 4 * N)
        run_pair(sorter, args, ["R0"], mem, f"n={N}")
        # sanity: translated output is really sorted
        out = struct.unpack(f"<{N}i", nt.read(holder[id(nt)], 4 * N)) if N else ()
        if list(out) != sorted(vals):
            results["fail"] += 1
            print(f"FAIL {sorter} n={N}: not sorted")

for s in [b"0", b"42", b"-17", b"  +123abc", b"0x7fffffff", b"0xFFFFFFFF", b"-2147483648", b"2147483648",
          b"99999999999", b"z", b"", b"0777", b"1e5", b"   -0x10"]:
    for base in (0, 10, 16, 8, 36):
        def args(m, s=s, base=base):
            sp = m.alloc(s + b"\0", 4)
            ep = m.alloc(b"\0" * 4, 4)
            return (sp, ep, base)
        def mem(m, a):
            return struct.pack("<I", struct.unpack("<I", m.read(a[1], 4))[0] - a[0])
        run_pair("_strtol", args, ["R0"], mem, f"{s!r} base {base}")
        run_pair("_strtoul", args, ["R0"], mem, f"{s!r} base {base}")
    run_pair("_atoi", lambda m, s=s: (m.alloc(s + b"\0", 4),), ["R0"], None, f"{s!r}")

# bsearch over a sorted array
arr = sorted(rnd.sample(range(-100000, 100000), 200))
for key in arr[::17] + [-100001, 100001, 5, arr[0], arr[-1]]:
    def args(m, key=key):
        k = m.alloc(struct.pack("<i", key), 4)
        b = m.alloc(struct.pack(f"<{len(arr)}i", *arr), 4)
        return (k, b, len(arr), 4, m.cmp)
    def norm(m, a):
        return b""
    ra, na = args(ref), args(nt)
    r = ref.call(fn["_bsearch"], ra)
    n = nt.call(fn["_bsearch"], na)
    ridx = (r["R0"] - ra[1]) if r["R0"] else -1
    nidx = (n["R0"] - na[1]) if n["R0"] else -1
    if ridx != nidx:
        results["fail"] += 1
        print(f"FAIL _bsearch key={key}: {ridx} vs {nidx}")
    else:
        results["pass"] += 1
print(f"libsystem_c: {results}")

# ---------------- libsystem_m ----------------
c_pass = dict(results)
man, fn, ref, nt = machines(sys.argv[3])
arm_of = {f["name"]: bool(f.get("arm")) for f in man["functions"] if f.get("name")}
dvals = [0.0, -0.0, 1.0, -1.0, 0.5, 2.0, 3.141592653589793, -2.5, 1e-300, 1e300, 123.456, -7.25e5, 1e-5,
         710.0, -745.0, float("inf"), float("-inf"), float("nan"), 5e-324, 0.1, 100.0, 1.5707963267948966]
fvals = [struct.unpack("<f", struct.pack("<f", v))[0] if math.isfinite(v) and abs(v) < 3e38
         else (v if not math.isfinite(v) else math.copysign(math.inf, v)) for v in dvals]
d2 = lambda v: struct.unpack("<Q", struct.pack("<d", v))[0]
f2 = lambda v: struct.unpack("<I", struct.pack("<f", v))[0]


def mcall(func, regs, keys):
    try:
        th = not arm_of.get(func, False)   # hand-written ARM-mode entries (e.g. _fmodl)
        r = ref.call(fn[func], (), regs=dict(regs), thumb=th)
        n = nt.call(fn[func], (), regs=dict(regs), thumb=th)
    except RuntimeError as e:
        results["fail"] += 1
        print(f"FAIL {func} {regs}: {e}")
        return None
    icount.setdefault(func, [0, 0])
    icount[func][0] += ref.insn_count
    icount[func][1] += nt.insn_count
    return r, n


one_d = ["_sinl", "_cosl", "_expl", "_logl", "_tanl", "_cbrtl"]
two_d = ["_powl", "_atan2l", "_fmodl"]
one_f = ["_sinf", "_cosf", "_expf", "_floorf"]
two_f = ["_powf", "_atan2f"]
avail = {f["name"]: f["mode"] for f in man["functions"] if f.get("name")}
skipped = []
for f in one_d + two_d + one_f + two_f:
    if avail.get(f) not in ("xlate", "native", "replace"):
        skipped.append(f"{f}({avail.get(f)})")
for f in one_d:
    if f in skipped or avail.get(f) not in ("xlate", "native", "replace"):
        continue
    for v in dvals:
        rn = mcall(f, {"D0": d2(v)}, [])
        if rn is None:
            continue
        r, n = rn
        check(f"{f}({v})", r, n, ["D0"] + SAVED)
for f in two_d:
    if avail.get(f) not in ("xlate", "native", "replace"):
        continue
    for v in dvals[:14]:
        for w in (2.0, -0.5, 3.0, 0.0, 1e10, -1.0):
            rn = mcall(f, {"D0": d2(v), "D1": d2(w)}, [])
            if rn is None:
                continue
            r, n = rn
            check(f"{f}({v},{w})", r, n, ["D0"] + SAVED)
for f in one_f:
    if avail.get(f) not in ("xlate", "native", "replace"):
        continue
    for v in fvals:
        rn = mcall(f, {"D0": f2(v)}, [])
        if rn is None:
            continue
        r, n = rn
        r["S0"], n["S0"] = r["D0"] & 0xFFFFFFFF, n["D0"] & 0xFFFFFFFF
        check(f"{f}({v})", r, n, ["S0"] + SAVED)
for f in two_f:
    if avail.get(f) not in ("xlate", "native", "replace"):
        continue
    for v in fvals[:14]:
        for w in (2.0, -0.5, 3.0, 0.0):
            rn = mcall(f, {"D0": f2(v) | (f2(w) << 32)}, [])
            if rn is None:
                continue
            r, n = rn
            r["S0"], n["S0"] = r["D0"] & 0xFFFFFFFF, n["D0"] & 0xFFFFFFFF
            check(f"{f}({v},{w})", r, n, ["S0"] + SAVED)
print(f"libsystem_m: pass={results['pass'] - c_pass['pass']} fail={results['fail'] - c_pass['fail']}; "
      f"not translated: {skipped}")
print("dynamic instruction ratio (translated/original):")
for k, (a, b) in sorted(icount.items()):
    print(f"  {k:12} {a:>10,} -> {b:>10,}  x{b / max(a, 1):.2f}")
print(f"TOTAL {results}")
sys.exit(1 if results["fail"] else 0)
