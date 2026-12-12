#!/usr/bin/env python3
"""Steady-state present rate from an NGLR boot log (emulator numbers): the rb 8 240x240 drawable,
present #60 to the last one logged; frags in the present line are cumulative per drawable."""
import re, sys
for f in sys.argv[1:]:
    pts = [(int(m.group(1)), int(m.group(2)), int(m.group(3))) for m in
           (re.search(r'^\s*(\d+)s \[NGLR\] present #(\d+) rb 8 240x240 .*?frags (\d+)', l) for l in open(f, errors='replace')) if m]
    pts = [p for p in pts if p[1] >= 60]
    t0, n0, f0 = pts[0]; t1, n1, f1 = pts[-1]
    perf = [l for l in open(f, errors='replace') if 'perf compiles' in l][-1]
    cm = re.search(r'compiles=(\d+) compile_ms=(\d+)', perf)
    print('%-8s presents %4d..%4d in %3ds = %.2f/s  frags/present %6.0f  frags/s %7.0f  compiles %s compile_ms %s' % (
        f.split('/')[-1].split('.')[0], n0, n1, t1 - t0, (n1 - n0) / (t1 - t0), (f1 - f0) / (n1 - n0), (f1 - f0) / (t1 - t0), cm.group(1), cm.group(2)))
