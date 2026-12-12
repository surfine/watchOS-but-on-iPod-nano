#!/usr/bin/env python3
"""Re-rank results/realinput.json with the fragment totals of another boot log (the last shprof line
per program wins). Usage: tools/rank.py BOOT_LOG > results/ranking.txt   (emulator numbers)"""
import json, re, sys, os
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
rows = json.load(open(os.path.join(ROOT, 'results', 'realinput.json')))
fr = {}
for l in open(sys.argv[1], errors='replace'):
    m = re.search(r'shprof ([0-9a-f]{16}) frags=(\d+)', l)
    if m: fr[m.group(1)] = int(m.group(2))
for r in rows: r['frags'] = fr.get(r['phash'], 0)
ci = sum(r['frags'] * (r['emu_interp'] + r['emu_cb']) for r in rows)
cn = sum(r['frags'] * ((r['emu_native'] if r['emu_native'] is not None else r['emu_interp']) + r['emu_cb']) for r in rows)
print('fragments from %s; emulated Cortex-A5 instructions per invocation (Unicorn), texture callbacks counted in totals' % os.path.basename(sys.argv[1]))
print('%-16s %9s %8s %8s %6s %7s %6s' % ('program', 'frags', 'interp', 'native', 'texcb', 'ratio', 'share'))
for r in sorted(rows, key=lambda r: -r['frags'] * r['emu_interp']):
    n = r['emu_native']
    print('%-16s %9d %8.1f %8s %6.0f %7s %5.1f%%' % (r['phash'], r['frags'], r['emu_interp'], '%.1f' % n if n is not None else '-', r['emu_cb'],
          '%.2fx' % (r['emu_interp'] / n) if n else '-', 100 * r['frags'] * r['emu_interp'] / sum(x['frags'] * x['emu_interp'] for x in rows)))
print('all traced fragment work, interp vs native (uncovered programs stay interp): %.3g vs %.3g instructions = %.2fx fewer' % (ci, cn, ci / cn))
