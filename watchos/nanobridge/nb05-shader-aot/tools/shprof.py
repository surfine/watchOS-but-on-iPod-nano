#!/usr/bin/env python3
"""Rank fragment programs by measured cost from a NB05_PROF boot log (last shprof block wins).
shader time = (stk - ctk) ticks over the sampled fragments (timer cost subtracted), scaled by
frags/sfr; draw time = whole glDraw* time attributed to the draw's FS program.
EMULATOR numbers (NanoEmu/QEMU on a loaded Mac): use them for ranking, not as device times."""
import json, re, sys, os
log = sys.argv[1]
corp = {}
here = os.path.dirname(os.path.abspath(__file__))
for l in open(os.path.join(here, '..', 'corpus', 'corpus.jsonl')):
    r = json.loads(l); corp.setdefault(r['phash'], r)
last = {}
for ln in open(log, errors='replace'):
    m = re.search(r'shprof ([0-9a-f]{16}) frags=(\d+) sfr=(\d+) sus=(\d+) draws=(\d+) dus=(\d+)(?: stk16=(\d+) ctk16=(\d+) tpu=(\d+))?', ln)
    if m: last[m.group(1)] = [int(x) if x else 0 for x in m.groups()[1:]]
rows = []
for h, (f, sf, su, d, du, stk, ctk, tpu) in last.items():
    tpu = tpu or 1
    net_us_per = ((stk - ctk) * 16 / tpu / sf) if sf and stk else (su / sf if sf else 0)
    rows.append((h, f, net_us_per, net_us_per * f / 1e3, d, du / 1e3))
T = sum(r[3] for r in rows) or 1; D = sum(r[5] for r in rows) or 1
print('%-16s %9s %9s %12s %6s %9s  %s' % ('program', 'frags', 'us/frag', 'shader ms', 'draws', 'draw ms', 'framework sha ncode'))
for h, f, u, t, d, dm in sorted(rows, key=lambda r: -r[3]):
    r = corp.get(h, {})
    print('%s %9d %9.2f %7.0f %4.1f%% %6d %6.0f %4.1f%%  %s %s %s' % (h, f, u, t, 100 * t / T, d, dm, 100 * dm / D, r.get('framework'), r.get('sha256', '?')[:12], r.get('ncode')))
print('total: %d fragments, shader %.0f ms (net of timer), draws %.0f ms' % (sum(r[1] for r in rows), T, D))
