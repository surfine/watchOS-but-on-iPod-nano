#!/usr/bin/env python3
"""Generate nanogles/guest/ng_macroctx.h: the EAGLMacroContext dispatch layout.

QuartzCore's OpenGL renderer does not call the exported gl* functions. It asks the
EAGLContext for -getMacroContextPrivate and calls through that table:
    fn = *(void **)(mc + off); fn(*(void **)mc, args...)
(nglr53: QuartzCore+0x3a204 loads mc[0x1d8] = glGetString(GL_EXTENSIONS) and
mc[0x1a4] = glGetIntegerv.)  OpenGLES.framework's own exports use the same table
through a TLS slot: s = TLS[0x78]; s[0x10] is the GLI context and s[off] the
function, so the macro context is s + 0x10 and slot offset = off - 0x10.

This script reads that offset for every exported gl* from the device's dyld cache,
takes prototypes from an Apple SDK's OpenGLES ES1/ES2/ES3 headers, and emits typed
C wrappers that drop the GLI context argument and call the (NanoGLES-patched)
export.  Only offsets and API names are emitted; no Apple code is copied.

Usage: gen_macroctx.py <dyld_shared_cache_armv7k> <OpenGLES.framework/Headers> <out.h>
"""
import re, struct, sys
from pathlib import Path
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB

cache, hdrs, out = sys.argv[1], Path(sys.argv[2]), Path(sys.argv[3])
mm = open(cache, 'rb').read()
mo, mc = struct.unpack_from('<II', mm, 16)
io, ic = struct.unpack_from('<II', mm, 24)
maps = [struct.unpack_from('<QQQII', mm, mo + 32 * i) for i in range(mc)]
def fo(a):
    for s, sz, o, _, _ in maps:
        if s <= a < s + sz: return o + a - s
base = None
for i in range(ic):
    a, _, _, po, _ = struct.unpack_from('<QQQII', mm, io + 32 * i)
    if mm[po:po + 80].split(b'\0')[0] == b'/System/Library/Frameworks/OpenGLES.framework/OpenGLES':
        base = a
off = fo(base)
ncmds = struct.unpack_from('<I', mm, off + 16)[0]; p = off + 28
for _ in range(ncmds):
    cmd, sz = struct.unpack_from('<II', mm, p)
    if cmd == 2: symoff, nsyms, stroff, _ = struct.unpack_from('<IIII', mm, p + 8)
    p += sz
md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)
slots = {}
for i in range(nsyms):
    sx, ty, _, _, val = struct.unpack_from('<IBBhI', mm, symoff + 12 * i)
    if not (ty & 0x0e == 0x0e and val): continue
    e = mm.find(b'\0', stroff + sx); name = mm[stroff + sx:e].decode()
    if not name.startswith('_gl'): continue
    a = val & ~1
    ins = list(md.disasm(mm[fo(a):fo(a) + 96], a))[:30]
    state = None      # register holding TLS[0x78]
    for k, x in enumerate(ins):
        if x.mnemonic in ('bx', 'pop') and k > 0 and state is None and x.mnemonic == 'bx' and x.op_str == 'lr' and not x.mnemonic.startswith('bxeq'):
            pass
        m = re.match(r'(\w+), \[(\w+), #(0x[0-9a-f]+)\]$', x.op_str)
        if not (x.mnemonic.startswith('ldr') and m): continue
        dst, src, o = m.group(1), m.group(2), int(m.group(3), 16)
        if o == 0x78: state = dst; continue
        if state and src == state and o not in (0x10,) and o > 0x10:
            if any(j.mnemonic in ('bx', 'blx') and j.op_str == dst for j in ins[k + 1:k + 8]):
                slots[name[1:]] = o - 0x10
                break
            if x.mnemonic.startswith('ldr') and dst != state:
                pass
# prototypes
TYPES_F = {'GLfloat', 'GLclampf'}
TYPES_64 = {'GLint64', 'GLuint64', 'GLint64EXT', 'GLuint64EXT'}
def cls(t):
    t = t.replace('const', '').strip()
    if '*' in t or t == 'GLsync': return 'void *'
    b = t.split()[-1] if t.split() else t
    if b in TYPES_F: return 'float'
    if b in TYPES_64: return 'unsigned long long'
    if b in ('void', 'GLvoid'): return 'void'
    return 'unsigned'
protos = {}
for h in ('ES1/gl.h', 'ES1/glext.h', 'ES2/gl.h', 'ES2/glext.h', 'ES3/gl.h', 'ES3/glext.h'):
    f = hdrs / h
    if not f.exists(): continue
    txt = re.sub(r'\s+', ' ', f.read_text(errors='replace'))
    for m in re.finditer(r'GL_API ([\w\s\*]+?)\s*(?:GL_APIENTRY\s+)?(gl\w+)\s*\(([^)]*)\)', txt):
        ret, name, args = m.group(1), m.group(2), m.group(3).strip()
        ps = [] if args in ('', 'void') else [a.strip() for a in args.split(',')]
        pt = []
        for a in ps:
            a = re.sub(r'\b(\w+)\s*$', '', a) if not a.endswith('*') else a  # drop param name
            a = re.sub(r'\[\d*\]', '*', a)
            pt.append(cls(a if a.strip() else 'GLuint'))
        protos.setdefault(name, (cls(ret.replace('GL_API', '')), pt))
# Apple desktop-derived exports that the iOS SDK headers do not declare
# (GL_APPLE_fence and friends; signatures as in the macOS OpenGL headers).
U, P = 'unsigned', 'void *'
for n, r, ps in (('glGenFencesAPPLE', 'void', [U, P]), ('glDeleteFencesAPPLE', 'void', [U, P]),
                 ('glSetFenceAPPLE', 'void', [U]), ('glIsFenceAPPLE', U, [U]), ('glTestFenceAPPLE', U, [U]),
                 ('glFinishFenceAPPLE', 'void', [U]), ('glTestObjectAPPLE', U, [U, U]),
                 ('glFinishObjectAPPLE', 'void', [U, U]), ('glGetQueryObjectivEXT', 'void', [U, U, P]),
                 ('glGetTexImage', 'void', [U, U, U, U, P]), ('glGetTexLevelParameterfv', 'void', [U, U, U, P]),
                 ('glGetTexLevelParameteriv', 'void', [U, U, U, P])):
    protos.setdefault(n, (r, ps))
rows = sorted((o, n) for n, o in slots.items() if n in protos)
skipped = sorted(n for n in slots if n not in protos)
maxoff = max(slots.values())
L = ['/* Generated by src/watchos/tools/gen_macroctx.py -- do not edit.',
     ' * EAGLMacroContext slot offsets measured from the 13V604 OpenGLES exports;',
     ' * prototypes from the SDK OpenGLES headers.  %d slots typed, %d without a prototype:' % (len(rows), len(skipped)),
     ' *   ' + (' '.join(skipped) or '(none)'),
     ' * Each wrapper runs its call on the context the table belongs to (ng_mc_enter/leave',
     ' * are defined by the includer), as the GLI dispatch does on the device. */',
     '#define NG_MC_BYTES 0x%x' % (maxoff + 4),
     '#define NG_MC_COUNT %d' % len(rows),
     'static void *ng_mc_fn[NG_MC_COUNT];']
for k, (o, n) in enumerate(rows):
    r, ps = protos[n]
    params = ''.join(', %s a%d' % (t, i) for i, t in enumerate(ps))
    args = ', '.join('a%d' % i for i in range(len(ps)))
    ftype = '%s (*)(%s)' % (r, ', '.join(ps) if ps else 'void')
    call = '((%s)ng_mc_fn[%d])(%s)' % (ftype, k, args)
    if r == 'void':
        body = 'void *p = ng_mc_enter(gli); %s; ng_mc_leave(p);' % call
    else:
        body = 'void *p = ng_mc_enter(gli); %s v = %s; ng_mc_leave(p); return v;' % (r, call)
    L.append('static %s ng_mc_%s(void *gli%s) { %s }' % (r, n, params, body))
L.append('static const struct { unsigned off; const char *name; void *wrap; } ng_mc_slots[NG_MC_COUNT] = {')
for o, n in rows: L.append('    { 0x%x, "%s", (void *)ng_mc_%s },' % (o, n, n))
L.append('};')
out.write_text('\n'.join(L) + '\n')
print('slots', len(slots), 'typed', len(rows), 'max', hex(maxoff), 'untyped', len(skipped))
for n in ('glGetString', 'glGetIntegerv', 'glViewport', 'glDrawArrays'): print(n, hex(slots.get(n, -1)))
