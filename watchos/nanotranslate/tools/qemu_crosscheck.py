#!/usr/bin/env python3
"""WO-13: run the translated libz _adler32 bare-metal under qemu-system-arm -cpu arm1176
(NanoEmu's QEMU 9.1.2) and compare with Unicorn (Cortex-A7 original, ARM1176 translated)
and Python zlib on the same inputs.

usage: qemu_crosscheck.py CACHE [outdir]
"""
import json, os, random, subprocess, sys, zlib, re
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")
sys.path.insert(0, ROOT)
from unicorn import arm_const as U
from nt.macho import DyldCache
from nt.difftest import Machine, load_manifest

QEMU = os.environ.get("QEMU", os.path.join(ROOT, "..", "..", "third_party/NanoEmu/emulator/build/qemu-system-arm"))
BASE = 0x00100000          # blob placed in versatilepb RAM (default base 0x3f000000 is not RAM there)
cache_path = sys.argv[1]
out = os.path.abspath(sys.argv[2] if len(sys.argv) > 2 else os.path.join(ROOT, "build/wo13"))
os.makedirs(out, exist_ok=True)

# 1. translate libz _adler32 at a base that fits the bare-metal machine
pre = os.path.join(out, "libz13")
subprocess.run([os.path.join(ROOT, ".venv/bin/python"), os.path.join(ROOT, "tools/ntc.py"), "--cache", cache_path,
                "--image", "/usr/lib/libz.1.dylib", "--roots", "_adler32", "--base", hex(BASE), "--out", pre],
               check=True, cwd=ROOT)
man = json.load(open(pre + ".json"))
blob = open(pre + ".bin", "rb").read()
fn = {f["name"]: f for f in man["functions"] if f.get("name")}
entry = fn["_adler32"]["xaddr"]
print(f"blob {len(blob)} bytes at {BASE:#x}; _adler32 translated entry {entry:#x} (arm={not fn['_adler32'].get('thumb', False)})")

# 2. inputs: same RNG recipe as tests/diff_libz.py (adler32 cases first), plus extras
rnd = random.Random(1)
lens = [0, 1, 2, 3, 7, 15, 16, 17, 31, 32, 33, 100, 255, 256, 1000, 3800, 5552, 5553, 6000, 11104, 20000]
cases = []
for L in lens:
    data = bytes(rnd.getrandbits(8) for _ in range(L))
    init = rnd.choice([1, rnd.getrandbits(32) & 0xFFF0FFF0])
    off = rnd.choice([0, 1, 2, 3])
    cases.append((init, off, data))
for L in (4, 5, 6, 8, 9, 63, 64, 65, 4096, 65521):
    for off in (0, 1, 2, 3):
        cases.append((rnd.choice([1, rnd.getrandbits(32)]), off, bytes(rnd.getrandbits(8) for _ in range(L))))
cases.append((1, 0, b"\xff" * 20000))  # worst-case accumulation

# 3. Unicorn: original (A7) from cache, translated (1176) from blob
cache = DyldCache(cache_path)
stubs, _, _ = load_manifest(man)
orig = fn["_adler32"]["addr"]
ref = Machine(cache.read, U.UC_CPU_ARM_CORTEX_A7)
nt = Machine(cache.read, U.UC_CPU_ARM_1176, stubs=stubs, blob=blob, blob_base=BASE)
exp = []
for init, off, data in cases:
    ra = ref.alloc(b"\0" * off + data) + off
    na = nt.alloc(b"\0" * off + data) + off
    r = ref.call(orig, (init, ra, len(data)))["R0"]
    n = nt.call(orig, (init, na, len(data)))["R0"]
    z = zlib.adler32(data, init) & 0xFFFFFFFF
    exp.append((r, n, z))

# 4. bare-metal harness
def words(b):
    b = b + b"\0" * (-len(b) % 4)
    return ", ".join(f"0x{int.from_bytes(b[i:i+4], 'little'):08x}" for i in range(0, len(b), 4)) or "0"

lines = [".syntax unified", ".arm", ".text", ".globl _start", "_start:",
         "  ldr sp, =0x00800000",
         "  mrc p15,0,r0,c1,c0,0", "  orr r0,r0,#(1<<22)", "  mcr p15,0,r0,c1,c0,0   @ SCTLR.U=1 (unaligned ldr/str, as the kernel will set)",
         "  mrc p15,0,r0,c1,c0,2", "  orr r0,r0,#(0xf<<20)", "  mcr p15,0,r0,c1,c0,2   @ CPACR cp10/11 full", "  mov r0,#0", "  mcr p15,0,r0,c7,c5,4   @ ISB",
         "  mov r0,#0x40000000", "  vmsr fpexc,r0",
         "  ldr r0,=0x62000000", "  mcr p15,0,r0,c13,c0,2  @ TPIDRURW = D bank (as in nt/difftest.py)",
         "  ldr r10,=table", "  ldr r11,=ncases", "  ldr r11,[r11]",
         "1: cmp r11,#0", "  beq 9f",
         "  ldr r0,[r10]", "  ldr r1,[r10,#4]", "  ldr r2,[r10,#8]",
         "  add r1,r10,#16", "  ldr r3,[r10,#4]", "  add r1,r1,r3          @ data pointer = bytes + misalignment offset",
         "  ldr r0,[r10]",
         "  ldr r4,=0x5a5a0004", "  ldr r5,=0x5a5a0005", "  ldr r6,=0x5a5a0006", "  ldr r7,=0x5a5a0007",
         "  ldr r8,=0x5a5a0008", "  ldr r9,=0x5a5a0009",
         "  push {r10,r11}", f"  ldr r12,=0x{entry:x}", "  blx r12", "  pop {r10,r11}",
         "  mov r3,r0",
         "  ldr r0,=0x5a5a0004", "  cmp r4,r0", "  ldr r0,=0x5a5a0005", "  cmpeq r5,r0", "  ldr r0,=0x5a5a0006", "  cmpeq r6,r0",
         "  ldr r0,=0x5a5a0007", "  cmpeq r7,r0", "  ldr r0,=0x5a5a0008", "  cmpeq r8,r0",   # r9 is caller-saved in armv7k AAPCS16, not checked
         
         "  movne r3,#0           @ callee-saved clobbered -> report 00000000 (checked against expectation)",
         "  mov r0,r3", "  bl puthex",
         "  ldr r3,[r10,#8]", "  ldr r2,[r10,#4]", "  add r3,r3,r2", "  add r3,r3,#16+3", "  bic r3,r3,#3", "  add r10,r10,r3",
         "  sub r11,r11,#1", "  b 1b",
         "9: ldr r0,=0x18", "  ldr r1,=0x20026", "  svc 0x123456   @ semihosting SYS_EXIT",
         "puthex: ldr r1,=0x101f1000", "  mov r2,#28",
         "2: lsr r3,r0,r2", "  and r3,r3,#15", "  cmp r3,#10", "  addlt r3,r3,#'0'", "  addge r3,r3,#('a'-10)", "  str r3,[r1]",
         "  subs r2,r2,#4", "  bge 2b", "  mov r3,#10", "  str r3,[r1]", "  bx lr",
         ".ltorg", ".data", ".align 2", "ncases: .word %d" % len(cases), "table:"]
for init, off, data in cases:
    lines.append(f"  .word 0x{init:08x}, {off}, {len(data)}, 0")
    lines.append(f"  .word {words(b'x' * 0 + bytes(off) + data)}")
asm = os.path.join(out, "harness.s")
open(asm, "w").write("\n".join(lines) + "\n")
subprocess.run(["arm-none-eabi-as", "-march=armv6kz", "-mfpu=vfpv2", "-o", asm + ".o", asm], check=True)
subprocess.run(["arm-none-eabi-ld", "-Ttext", "0x10000", "-e", "_start", "-o", os.path.join(out, "harness.elf"), asm + ".o"], check=True)

# 5. run
cmd = [QEMU, "-M", "versatilepb", "-cpu", "arm1176", "-m", "64", "-nographic", "-monitor", "none", "-semihosting",
       "-serial", "stdio", "-kernel", os.path.join(out, "harness.elf"),
       "-device", f"loader,file={pre}.bin,addr={BASE:#x},force-raw=on"]
print("cmd:", " ".join(cmd))
p = subprocess.run(cmd, capture_output=True, text=True, timeout=300)
got = [int(x, 16) for x in re.findall(r"^[0-9a-f]{8}$", p.stdout, re.M)]
print(f"qemu rc={p.returncode}, {len(got)} results for {len(cases)} cases")
bad = 0
for i, ((init, off, data), (r, n, z), q) in enumerate(zip(cases, exp, got + [None] * len(cases))):
    ok = (q == r == n == z)
    if not ok:
        bad += 1
        print(f"MISMATCH case {i} len={len(data)} off={off}: unicorn-A7={r:#x} unicorn-1176-xlate={n:#x} zlib={z:#x} qemu-1176-xlate={q if q is None else hex(q)}")
print(f"{len(cases) - bad}/{len(cases)} agree (qemu arm1176 translated == unicorn A7 original == unicorn 1176 translated == python zlib)")
if p.stderr.strip():
    print("qemu stderr:", p.stderr.strip()[:500])
sys.exit(1 if bad or len(got) != len(cases) else 0)
