import sys, struct
sys.path.insert(0, '/tmp/n31w/pylibs')
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB

path = sys.argv[1]
d = open(path, 'rb').read()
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

want = {}
# 1) service name string
for t in (b'com.apple.CARenderServer',):
    i = d.find(t)
    if i >= 0:
        va = o2v(i)
        want[va] = 'CSTR ' + t.decode()
        print('cstring', hex(va), t.decode())
    else:
        print('cstring NOT FOUND', t.decode())

# __cfstring indirect
for (sseg, sn, saddr, ssize, soff) in sects:
    if sn == '__cfstring':
        fo = v2o(saddr)
        for k in range(0, ssize, 16):
            isa, flags, cstr, ln = struct.unpack_from('<IIII', d, fo + k)
            if cstr in want:
                cfa = saddr + k
                want[cfa] = '__cfstring->' + want[cstr]
                print('  cfstring', hex(cfa), '->', hex(cstr))

# 2) CA mach message ids
IMMS = {40203: 'CTX_CREATE(40203)', 40303: 'CTX_REPLY(40303)',
        40002: 'COMMIT(40002)', 40001: 'MSG_40001', 40003: 'MSG_40003'}
for v, lab in IMMS.items():
    want[v] = 'IMM ' + lab

text = [s for s in sects if s[1] == '__text'][0]
print('__text', hex(text[2]), hex(text[3]))
tfo = v2o(text[2])
print('__text file offset', hex(tfo))
code = d[tfo:tfo+text[3]]
base = text[2]
md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)
md.detail = False
md.skipdata = True
regs = {}
hits = []
n = 0
for insn in md.disasm(code, base):
    if insn.id == 0:
        continue
    n += 1
    m, op = insn.mnemonic, insn.op_str
    if m in ('movw', 'movt'):
        try:
            r = op.split(',')[0].strip()
            imm = int(op.split(',')[1].strip().lstrip('#'), 0)
        except Exception:
            continue
        old = regs.get(r, 0)
        regs[r] = (imm if m == 'movw' else ((old & 0xffff) | (imm << 16))) & 0xffffffff
        if regs[r] in want:
            hits.append((insn.address, want[regs[r]], 'movw/movt reg=' + r))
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
            hits.append((insn.address, want[val], 'literal@' + hex(pool)))
    # mov rX, #imm  (small immediates)
    elif m in ('mov', 'movs', 'mov.w') and op.startswith('r') and '#' in op:
        try:
            imm = int(op.split('#')[1], 0)
        except Exception:
            continue
        if imm in want:
            hits.append((insn.address, want[imm], 'mov #imm'))
print('decoded', n, 'insns; hits', len(hits))
for (a, s, how) in sorted(hits):
    print('  HIT', hex(a), how, s)
