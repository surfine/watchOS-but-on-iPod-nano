"""Run a bare-metal ARMv7 ELF in Unicorn from `entry` to its bkpt and print the instructions
executed per function, divided by the number of calls the harness makes (1024).
Usage: count.py harness.elf"""
import bisect, collections, subprocess, sys
from unicorn import Uc, UcError, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_SP, UC_ARM_REG_C1_C0_2, UC_ARM_REG_FPEXC

elf = sys.argv[1]
binf = elf + '.bin'
subprocess.run(['arm-none-eabi-objcopy', '-O', 'binary', elf, binf], check=True)
syms = []
for line in subprocess.run(['arm-none-eabi-nm', '-n', elf], capture_output=True, text=True).stdout.splitlines():
    f = line.split()
    if len(f) == 3 and f[1] in 'tT':
        syms.append((int(f[0], 16), f[2]))
entry = [a for a, n in syms if n == 'entry'][0]
code = open(binf, 'rb').read()
mu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
mu.mem_map(0x10000, 0x200000)
mu.mem_write(0x10000, code)
mu.mem_map(0x800000, 0x100000)
mu.reg_write(UC_ARM_REG_SP, 0x8f0000)
mu.reg_write(UC_ARM_REG_C1_C0_2, mu.reg_read(UC_ARM_REG_C1_C0_2) | (0xf << 20))   # VFP/NEON access
mu.reg_write(UC_ARM_REG_FPEXC, 0x40000000)                                         # VFP enable
hits = collections.Counter()
mu.hook_add(UC_HOOK_CODE, lambda uc, a, s, u: hits.__setitem__(a, hits[a] + 1))
try:
    mu.emu_start(entry, 0x10000 + len(code) + 0x1000, count=50_000_000)
except UcError:
    pass   # the bkpt at the end of entry stops the run
addrs = [a for a, _ in syms]
per = collections.Counter()
for a, c in hits.items():
    per[syms[bisect.bisect_right(addrs, a) - 1][1]] += c
for name, c in per.most_common():
    print(f'{name} {c / 1024:.1f}')
