import sys, struct
path = sys.argv[1]
d = open(path, 'rb').read()
ncmds = struct.unpack_from('<I', d, 16)[0]
off = 28
segs = []
bind_off = bind_size = None
for _ in range(ncmds):
    cmd, cmdsize = struct.unpack_from('<II', d, off)
    if cmd == 1:
        name = d[off+8:off+24].rstrip(b'\0').decode()
        vmaddr, vmsize, fileoff, filesize = struct.unpack_from('<IIII', d, off+24)
        segs.append((name, vmaddr, vmsize, fileoff, filesize))
    elif cmd in (0x22, 0x80000022):
        (ro, rs, bo, bs, wo, ws, lo, ls, eo, es) = struct.unpack_from('<IIIIIIIIII', d, off+8)
        bind_off, bind_size = bo, bs
        lazy_off, lazy_size = lo, ls
        print('dyld info: bind', hex(bo), bs, 'lazy', hex(lo), ls)
    off += cmdsize

def read_uleb(b, i):
    r = 0; s = 0
    while True:
        c = b[i]; i += 1
        r |= (c & 0x7f) << s
        if not (c & 0x80):
            return r, i
        s += 7

def read_sleb(b, i):
    r = 0; s = 0
    while True:
        c = b[i]; i += 1
        r |= (c & 0x7f) << s
        s += 7
        if not (c & 0x80):
            if c & 0x40:
                r -= (1 << s)
            return r, i

def parse(blob, label):
    i = 0
    seg = None; segoff = 0; sym = None; typ = 1; addend = 0
    out = []
    n = len(blob)
    while i < n:
        op = blob[i]; i += 1
        opcode = op & 0xF0
        imm = op & 0x0F
        if opcode == 0x00:
            break
        elif opcode == 0x10:
            pass
        elif opcode == 0x20:
            _, i = read_uleb(blob, i)
        elif opcode == 0x30:
            pass
        elif opcode == 0x40:
            j = blob.index(b'\0', i)
            sym = blob[i:j].decode(); i = j + 1
        elif opcode == 0x50:
            typ = imm
        elif opcode == 0x60:
            addend, i = read_sleb(blob, i)
        elif opcode == 0x70:
            seg = imm
            segoff, i = read_uleb(blob, i)
        elif opcode == 0x80:
            v, i = read_uleb(blob, i)
            segoff += v
        elif opcode == 0x90:
            out.append((segs[seg][1] + segoff, sym, typ))
            segoff += 4
        elif opcode == 0xA0:
            v, i = read_uleb(blob, i)
            out.append((segs[seg][1] + segoff, sym, typ))
            segoff += 4 + v
        elif opcode == 0xB0:
            out.append((segs[seg][1] + segoff, sym, typ))
            segoff += 4 + imm * 4
        elif opcode == 0xC0:
            cnt, i = read_uleb(blob, i)
            skip, i = read_uleb(blob, i)
            for _k in range(cnt):
                out.append((segs[seg][1] + segoff, sym, typ))
                segoff += 4 + skip
        else:
            print('unknown opcode', hex(op)); break
    print(label, 'binds:', len(out))
    return out

res = []
if bind_off:
    res += parse(d[bind_off:bind_off+bind_size], 'bind')
if lazy_off and lazy_size:
    res += parse(d[lazy_off:lazy_off+lazy_size], 'lazy')

want = [0xfff0, 0xfff4, 0xfff8, 0xffe8, 0xffc4, 0x10000, 0x10044]
m = {a: s for (a, s, t) in res}
print('--- 目标 classref 槽:')
for a in want:
    print(' ', hex(a), '->', m.get(a, '(unbound)'))
print('--- 所有 OBJC_CLASS 绑定:')
for (a, s, t) in sorted(res):
    if s and 'OBJC_CLASS' in s:
        print(' ', hex(a), s)
