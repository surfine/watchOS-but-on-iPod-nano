#!/usr/bin/env python3
"""Summarise every N31 SWAP248 (watchOS 2.1 SwapEnd, 584-byte) payload dump.

Prints, per dump, the non-zero words with their index, and aggregates which
indices are EVER non-zero across all logs, so a wrong layer-surface offset is
visible instead of being assumed.

Usage: python3 -I tools/swap248_dump.py run/logs/*.serial.log
"""
import re
import sys
from collections import defaultdict

re_dump = re.compile(r'N31 SWAP248 dump=(\d+) hasLayer=(\d+):\s*(.*)')
nz_by_idx = defaultdict(set)
count = 0
haslayer1 = 0
rows = []

for path in sys.argv[1:]:
    try:
        fh = open(path, 'r', errors='replace')
    except OSError:
        continue
    with fh:
        for line in fh:
            m = re_dump.search(line)
            if not m:
                continue
            count += 1
            dnum, haslayer, rest = m.group(1), int(m.group(2)), m.group(3)
            if haslayer:
                haslayer1 += 1
            words = rest.split()
            nz = [(i, w) for i, w in enumerate(words) if w not in ('0',)]
            for i, w in nz:
                nz_by_idx[i].add(w)
            rows.append((path.split('/')[-1], dnum, haslayer, len(words), nz))

print('dumps=%d  hasLayer=1 count=%d' % (count, haslayer1))
print()
print('=== indices ever non-zero (index: distinct values) ===')
for i in sorted(nz_by_idx):
    vals = sorted(nz_by_idx[i])
    show = vals if len(vals) <= 10 else vals[:10] + ['...(%d total)' % len(vals)]
    print('  w[%-3d] %s' % (i, ' '.join(show)))
print()
print('=== first 12 dumps (non-zero words only) ===')
for path, dnum, haslayer, n, nz in rows[:12]:
    print('  %-28s dump=%s hasLayer=%d words=%d  %s' % (
        path, dnum, haslayer, n, ' '.join('w%d=%s' % (i, w) for i, w in nz)))
print()
print('=== does any dump have a small int (1..8) outside w1/w3/w6? ===')
for i in sorted(nz_by_idx):
    if i in (1, 3, 6):
        continue
    small = [v for v in nz_by_idx[i] if re.fullmatch(r'[1-8]', v)]
    if small:
        print('  w[%d] small values: %s' % (i, ' '.join(sorted(small))))
