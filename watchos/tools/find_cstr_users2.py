import sys, struct
sys.path.insert(0, '/tmp/n31w/pylibs')
from capstone import Cs, CS_ARCH_ARM, CS_MODE_ARM, CS_MODE_THUMB

path = sys.argv[1]
d = open(path, 'rb').read()
magic = struct.unpack_from('<I', d, 0)[0]
ncmds = struct.unpack_from('<I', d, 16)[0]
off = 28
segs, sects = [], []
for _ in range(ncmds):
    cmd, cmdsize = struct.unpack_from('<II', d, off)
    if cmd == 1:
        name = d[off+8:off+24].rstrip(b'\0').decode()
        vmaddr, vmsize, fileoff, filesize = struct.unpack_from('<IIII', d, off+24)
        segs.append((name, vmaddr, vmsize, fileoff, filesize))
        nsects = struct.unpack_from('<I', d, off+48)[0]
        so = off + 56
        for _i in range(nsects):
            sn = d[so:so+16].rstrip(b'\0').decode()
            sseg = d[so+16:so+24].rstrip(b'\0').decode()
            saddr, ssize, soff = struct.unpack_from('<III', d, so+32)
            sects.append((sseg, sn, saddr, ssize, soff))
            so += 68
    off += cmdsize

def o2v(o):
    for (n, vm, vs, fo, fs) in segs:
        if fo <= o < fo + fs:
            return vm + (o - fo)
    return None

def v2o(va):
    for (n, vm, vs, fo, fs) in segs:
        if vm <= va < vm + vs:
            return fo + (va - vm)
    return None

targets = [b'Detected display was off', b'Waking the display for', b'Device has a display watchdog',
           b'Forcing display to be on', b'Display timeout not active', b'Resetting the display timeout']
want = {}
for t in targets:
    i = d.find(t)
    if i >= 0:
        va = o2v(i)
        want[va] = t.decode()
        print('cstr', hex(va), t.decode())

# __cfstring entries: {isa, flags, cStr, length}
for (sseg, sn, saddr, ssize, soff) in sects:
    if sn == '__cfstring':
        print('__cfstring', hex(saddr), hex(ssize))
        for k in range(0, ssize, 16):
            isa, flags, cstr, ln = struct.unpack_from('<IIII', d, soff + k)
            if cstr in want:
                cfa = saddr + k
                want[cfa] = '__cfstring->' + want[cstr]
                print('  cfstring', hex(cfa), '->', hex(cstr), want[cstr])

# literal pool / data 4-byte occurrences
print('--- raw 4-byte occurrences of target addrs:')
for va, label in list(want.items()):
    pat = struct.pack('<I', va)
    i = 0
    locs = []
    while True:
        i = d.find(pat, i)
        if i < 0:
            break
        locs.append(i)
        i += 1
    print(' ', hex(va), label, 'count', len(locs), [hex(o2v(x) or x) for x in locs[:12]])

text = [s for s in sects if s[1] == '__text'][0]
code = d[text[4]:text[4]+text[3]]
base = text[2]
md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)
md.detail = True
regs = {}
hits = []
for insn in md.disasm(code, base):
    m, op = insn.mnemonic, insn.op_str
    if m in ('movw', 'movt'):
        try:
            r = op.split(',')[0].strip()
            imm = int(op.split(',')[1].strip().lstrip('#'), 0)
        except Exception:
            continue
        old = regs.get(r, 0)
        regs[r] = (imm if m == 'movw' else ((old & 0xffff) | (imm << 16))) & 0xffffffff
    elif m == 'add' and 'pc' in op:
        try:
            r = op.split(',')[0].strip()
            tgt = (insn.address + 4 + regs.get(r, 0)) & 0xffffffff
        except Exception:
            continue
        if tgt in want:
            hits.append((insn.address, want[tgt], 'movw/movt+add pc'))
    elif m.startswith('ldr') and '[pc' in op:
        try:
            r = op.split(',')[0].strip()
            inside = op[op.index('[')+1:op.index(']')]
            parts = [p.strip() for p in inside.split(',')]
            imm = int(parts[1].lstrip('#'), 0) if len(parts) > 1 else 0
            pool = ((insn.address + 4) & ~3) + imm
            po = v2o(pool)
            if po is None:
                continue
            val = struct.unpack_from('<I', d, po)[0]
        except Exception:
            continue
        if val in want:
            hits.append((insn.address, want[val], 'literal pool @' + hex(pool)))
print('--- code hits:', len(hits))
for (a, s, how) in hits:
    print('  HIT', hex(a), how, repr(s))
