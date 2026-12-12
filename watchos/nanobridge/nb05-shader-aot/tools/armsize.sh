#!/bin/bash
# Cross-compile the generated shader files and ngsl.c for the guest (same flags as the guest build)
# and report code size per form and for the hot program.
set -euo pipefail
cd "$(dirname "$0")/.."
W=nanogles-work/sw; HOT="${1:-49bfb72367f894bf}"
CF="-target armv7k-apple-ios9.0 -O2 -ffixed-r9 -fno-stack-protector -w"
for v in aotgen native_all native_live; do clang $CF -I$W -c build/$v.c -o build/$v.armv7k.o; done
clang $CF -I$W -c $W/ngsl.c -o build/ngsl.armv7k.o
python3 -I - "$HOT" <<'PY'
import subprocess, re, sys
hot = sys.argv[1]
def syms(o):
    t = subprocess.run(['otool','-l',o],capture_output=True,text=True).stdout
    m = re.search(r'sectname __text\s+segname __TEXT\s+addr 0x[0-9a-f]+\s+size 0x([0-9a-f]+)', t)
    tsize = int(m.group(1),16)
    out = subprocess.run(['nm','-n','--defined-only',o],capture_output=True,text=True).stdout
    L = []
    for l in out.splitlines():
        p = l.split()
        if len(p) >= 3 and p[1].lower() == 't': L.append((int(p[0],16), p[2]))
    L.sort(); sizes = {}
    for i,(a,n) in enumerate(L):
        sizes[n] = (L[i+1][0] if i+1 < len(L) else tsize) - a
    return tsize, sizes
for v in ['aotgen','native_all','native_live']:
    ts, s = syms('build/%s.armv7k.o' % v)
    fn = {k: x for k, x in s.items() if re.search(r'(aot|nat)_[0-9a-f]{16}$', k)}
    h = [x for k, x in fn.items() if hot in k]
    print('%-12s __text %7d B  %2d programs  mean %5d B/program  hot %s: %s B' % (v, ts, len(fn), ts // max(len(fn),1), hot, h[0] if h else 'n/a'))
ts, s = syms('build/ngsl.armv7k.o')
print('ngsl.c (compiler+interpreter) __text %d B; exec_interp %s B, gen1 %s B' % (ts, s.get('_exec_interp', '?'), s.get('_gen1', '?')))
PY
