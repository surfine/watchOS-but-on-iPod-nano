#!/usr/bin/env python3
"""Real-input differential + emulated-ARM instruction counts for every traced program, and the
cost ranking: guest fragment count (exact, from the NB05_PROF log) x emulated interpreter
instructions per fragment on that program's real inputs.

  python3 -I tools/realinput.py TRACE_DIR BOOT_LOG > results/realinput.txt
Needs build/ from tools/build_cache.sh + tools/build_native.sh, and NanoTranslate's venv (Unicorn)."""
import json, os, re, subprocess, sys
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(HERE)
VPY = os.path.join(ROOT, '..', '..', 'NanoTranslate', '.venv', 'bin', 'python')
tdir, log = sys.argv[1], sys.argv[2]
src = {}
for l in open(os.path.join(ROOT, 'corpus', 'corpus.jsonl')):
    r = json.loads(l)
    if r['stage'] == 'fragment' and r['ngsl_ok'] and 'runtime-shdump' in [p['kind'] for p in r['provenance']]:
        src.setdefault(r['phash'], os.path.join(ROOT, 'corpus', r['file']))
frags = {}
for ln in open(log, errors='replace'):
    m = re.search(r'shprof ([0-9a-f]{16}) frags=(\d+)', ln)
    if m: frags[m.group(1)] = int(m.group(2))
blob = os.path.join(ROOT, 'build', 'cache', 'ngsl_cache.bin')
rows, fails = [], 0
for f in sorted(os.listdir(tdir)):
    h = f.split('.')[0]
    if h not in src: print('%s: no corpus source (vertex or not captured)' % h); continue
    t = os.path.join(tdir, f)
    out = {}
    for mode, exe, env in (('all', 'replay_all', {}), ('live', 'replay_live', {'NB05_LIVE': '1'})):
        p = subprocess.run([os.path.join(ROOT, 'build', exe), '-reps', '50', blob, t, src[h]], capture_output=True, text=True, env=dict(os.environ, **env))
        out[mode] = p.stdout; fails += p.returncode != 0
        if p.returncode: print(p.stdout, p.stderr)
    e = subprocess.run([VPY, '-I', os.path.join(HERE, 'emu_bench.py'), os.path.join(ROOT, 'build', 'emu_live.elf'), blob, t, src[h], '--outputs-only'],
                       capture_output=True, text=True)
    if e.returncode: print(e.stdout, e.stderr); fails += 1; continue
    ii = re.search(r'interp\s+([\d.]+) instructions.*?\+([\d.]+) in texture.*?identical', e.stdout)
    nn = re.search(r'native\s+([\d.]+) instructions.*vs guest: (\d+)/(\d+)', e.stdout)
    ig = re.search(r'interp .*vs guest: (\d+)/(\d+)', e.stdout)
    nrec = re.search(r'(\d+) trace records', out['all'])
    ident = re.findall(r'(\w+)\s+vs guest: (\d+)/(\d+)', out['all'] + out['live'])
    ns = re.search(r'interp ([\d.]+)\s+loaded ([\d.]+)\s+native ([\d.]+)', out['live'])
    row = dict(phash=h, frags=frags.get(h, 0), records=int(nrec.group(1)) if nrec else 0,
               emu_interp=float(ii.group(1)), emu_cb=float(ii.group(2)), emu_native=float(nn.group(1)) if nn else None,
               emu_ident='%s/%s interp, %s/%s native' % (ig.group(1), ig.group(2), nn.group(2), nn.group(3)) if nn else '',
               mac_ident=' '.join('%s %s/%s' % x for x in ident), mac_ns=ns.groups() if ns else None)
    row['cost'] = row['frags'] * row['emu_interp']
    rows.append(row)
tot = sum(r['cost'] for r in rows) or 1
print('ranking by guest fragments x emulated interpreter instructions/fragment (real inputs):')
for r in sorted(rows, key=lambda r: -r['cost']):
    print('%s frags %8d  interp %7.1f  native %6s instr/inv (+%.0f tex cb)  share %5.1f%%  emu %s | mac %s | mac ns live i/l/n %s' % (
        r['phash'], r['frags'], r['emu_interp'], '%.1f' % r['emu_native'] if r['emu_native'] else '-', r['emu_cb'], 100 * r['cost'] / tot, r['emu_ident'], r['mac_ident'], r['mac_ns']))
json.dump(rows, open(os.path.join(ROOT, 'results', 'realinput.json'), 'w'), indent=1)
print('%s realinput: %d programs, %d failures' % ('FAIL' if fails else 'PASS', len(rows), fails))
sys.exit(1 if fails else 0)
