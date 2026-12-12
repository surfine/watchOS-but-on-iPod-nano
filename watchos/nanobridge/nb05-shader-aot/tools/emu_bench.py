#!/usr/bin/env python3
"""Emulated-ARM measurement of one program on real guest inputs (Unicorn, ARMv7-A thumb2 + VFPv4).

  NanoTranslate/.venv/bin/python -I tools/emu_bench.py HARNESS.elf BLOB.bin TRACE.trc SHADER.glsl [--outputs-only]

The harness (emu/build.sh) contains the guest's ngsl.c interpreter, the NGSB device loader and
one generated native file, built for Cortex-A5 (-mcpu=cortex-a5 -mfpu=neon-vfpv4, hard float,
-O2 -ffixed-r9: the guest's options, but ELF/AAPCS instead of the armv7k Mach-O ABI).
For every trace record it runs the interpreter and the native function through ngsl_exec,
checks rc and registers against the guest's own output, and counts the instructions executed
inside ngsl_exec (texture-sample callbacks counted separately and reported apart).
These are EMULATED INSTRUCTION COUNTS, not cycles: Unicorn has no Cortex-A5 timing model.
The instruction mix (VFP / load-store / branch) is printed so a cycle estimate can be argued."""
import os, hashlib, struct, subprocess, sys
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_HOOK_CODE, UcError
from unicorn.arm_const import *
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB

def syms(elf):
    out = subprocess.run(['arm-none-eabi-nm', elf], capture_output=True, text=True, check=True).stdout
    return {p[2]: int(p[0], 16) for p in (l.split() for l in out.splitlines()) if len(p) == 3}

def load_entry(blob, src):
    sha = hashlib.sha256(src).digest()
    n, eoff = struct.unpack_from('<II', blob, 12)
    for i in range(n):
        e = eoff + 48 * i
        if blob[e:e + 32] == sha:
            off, ln, fnv, st = struct.unpack_from('<IIII', blob, e + 32)
            return blob[off:off + ln], st
    raise SystemExit('source not in blob')

def main():
    elf, blobp, trcp, srcp = sys.argv[1:5]
    outputs_only = '--outputs-only' in sys.argv
    S = syms(elf)
    binp = elf + '.bin'
    subprocess.run(['arm-none-eabi-objcopy', '-O', 'binary', '-j', '.text', '-j', '.rodata', '-j', '.data', elf, binp], check=True)
    image = open(binp, 'rb').read()
    rec, stage = load_entry(open(blobp, 'rb').read(), open(srcp, 'rb').read())
    trc = open(trcp, 'rb').read()
    offs, o = [], 0
    while o + 16 <= len(trc):
        mg, nr, rc, ns = struct.unpack_from('<IiiI', trc, o)
        need = 16 + 8 * nr + 44 * ns
        if mg != 0x5254424e or o + need > len(trc): break
        offs.append(o); o += need
    offs = offs[:512]
    trc = trc[:o]
    uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
    MEM = 0x00400000
    uc.mem_map(0, MEM)
    uc.mem_write(0x10000, image)
    uc.mem_write(S['nb_rec'], rec)
    uc.mem_write(S['nb_rec_len'], struct.pack('<I', len(rec)))
    uc.mem_write(S['nb_stage'], struct.pack('<i', stage))
    uc.mem_write(S['nb_trace'], trc)
    uc.mem_write(S['nb_off'], struct.pack('<%dI' % len(offs), *offs))
    uc.mem_write(S['nb_nt'], struct.pack('<i', len(offs)))
    uc.reg_write(UC_ARM_REG_C1_C0_2, uc.reg_read(UC_ARM_REG_C1_C0_2) | (0xf << 20))   # CPACR: cp10/cp11
    uc.reg_write(UC_ARM_REG_FPEXC, 0x40000000)
    RET = 0x3ff000
    LIMIT = int(os.environ.get('NB05_EMU_LIMIT', '20000000'))
    uc.mem_write(RET, b'\x00\xbf\x00\xbf')   # nop; we stop at RET
    def call(fn, *args):
        for i, a in enumerate(args): uc.reg_write(UC_ARM_REG_R0 + i, a & 0xffffffff)
        uc.reg_write(UC_ARM_REG_SP, 0x3f0000)
        uc.reg_write(UC_ARM_REG_LR, RET | 1)
        uc.emu_start(S[fn] | 1, RET, count=LIMIT)
        if uc.reg_read(UC_ARM_REG_PC) & ~1 != RET:   # instruction cap hit: report instead of hanging
            raise SystemExit('%s%s did not return within %d instructions (pc %#x)' % (fn, args, LIMIT, uc.reg_read(UC_ARM_REG_PC)))
        r = uc.reg_read(UC_ARM_REG_R0)
        return r - (1 << 32) if r & 0x80000000 else r
    has_native = call('nb_setup')
    if has_native < 0: raise SystemExit('device loader rejected the record')
    cs = Cs(CS_ARCH_ARM, CS_MODE_THUMB)
    exec_lo = S['ngsl_exec']; samp = S['rsample'] if 'rsample' in S else None
    st = {'in': False, 'ret': 0, 'n': 0, 'cb': 0, 'cbret': None, 'mix': {}}
    cache = {}
    def hook(uc_, addr, size, _):
        if not st['in']:
            if addr == exec_lo:
                st['in'] = True; st['ret'] = uc_.reg_read(UC_ARM_REG_LR) & ~1
            else:
                return
        if addr == st['ret']:
            st['in'] = False; return
        if st['cbret'] is not None:
            if addr == st['cbret']: st['cbret'] = None
            else: st['cb'] += 1; return
        if samp is not None and addr == samp:
            st['cbret'] = uc_.reg_read(UC_ARM_REG_LR) & ~1; st['cb'] += 1; return
        st['n'] += 1
        k = cache.get(addr)
        if k is None:
            b = bytes(uc_.mem_read(addr, size)); ins = next(cs.disasm(b, addr), None)
            m = ins.mnemonic if ins else '?'
            k = 'vfp' if m.startswith('v') and not m.startswith(('vldr', 'vstr', 'vld', 'vst', 'vpush', 'vpop', 'vmov')) else \
                'vmov' if m.startswith('vmov') else \
                'mem' if m.startswith(('ldr', 'str', 'ldm', 'stm', 'push', 'pop', 'vldr', 'vstr', 'vld', 'vst', 'vpush', 'vpop')) else \
                'branch' if m.startswith(('b', 'cb', 'tb')) and m not in ('bic', 'bics', 'bfi', 'bfc') else 'alu'
            cache[addr] = k
        st['mix'][k] = st['mix'].get(k, 0) + 1
    uc.hook_add(UC_HOOK_CODE, hook)
    res = {}
    for path, name in ((0, 'interp'), (1, 'native')):
        if path == 1 and not has_native:
            print('native: no native function for this program in the harness'); continue
        st.update(n=0, cb=0, mix={})
        bad = 0
        for i in range(len(offs)):
            r = call('nb_run', i, path, 1 if (outputs_only and path == 1) else 0)
            bad += r != 0
        res[name] = (st['n'], st['cb'], dict(st['mix']), bad)
    n = len(offs)
    print('emulated ARMv7-A thumb2/VFPv4 (Unicorn %s), %d real guest records' % (__import__('unicorn').__version__, n))
    for name, (ins, cb, mix, bad) in res.items():
        print('  %-7s %7.1f instructions/invocation in ngsl_exec (+%.1f in texture callbacks)  mix %s  vs guest: %d/%d identical' % (
            name, ins / n, cb / n, {k: round(v / n, 1) for k, v in sorted(mix.items())}, n - bad, n))
    if 'native' in res and 'interp' in res:
        print('  native/interp instruction ratio: %.2fx fewer' % (res['interp'][0] / max(res['native'][0], 1)))

if __name__ == '__main__':
    main()
