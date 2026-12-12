#!/usr/bin/env python3
"""Build corpus/ and corpus.jsonl from captured and statically extracted shaders.

  python3 -I tools/build_corpus.py

Inputs (copied read-only from the NanoGLES session's harvest, see corpus/README.md):
  corpus/raw/h51/<fnv1a64>.<v|f>.glsl      runtime capture (guest `shdump`, 5 snapgen boots)
  corpus/raw/harvest/hv*.out               boot logs of those captures (compile order)
  corpus/raw/ntk-static/*.glsl             strings extracted from NanoTimeKit / NanoUniverse
Outputs:
  corpus/src/<sha256[:16]>.<v|f>.glsl     one file per distinct source (Apple-derived: git-ignored)
  corpus/corpus.jsonl                      one record per distinct source
  corpus/links.jsonl                       VS/FS pairs (observed compile order + interface check)
Key: sha256 of the exact source bytes the guest compiler received (stable, content only).
`body_sha256` hashes the part after Jet's `#line 0` preamble, so a runtime capture and a
static string of the same shader meet there."""
import glob, hashlib, json, os, re, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
C = os.path.join(ROOT, 'corpus')
DSC = os.environ.get('NT_DSC') or sys.exit('set NT_DSC to the watchOS 2.2.2 dyld_shared_cache_armv7k path')
sys.path.insert(0, HERE)

def body_of(src):
    i = src.find('#line 0\n')
    return src[i + 8:] if i >= 0 else src

def main():
    files = []
    for p in sorted(glob.glob(os.path.join(C, 'raw/h51/*.glsl'))):
        files.append((p, 'runtime-shdump'))
    for p in sorted(glob.glob(os.path.join(C, 'raw/ntk-static/*.glsl'))):
        files.append((p, 'static-dsc-string'))
    meta = {}
    out = subprocess.run([os.path.join(HERE, 'ngsl_meta')] + [p for p, _ in files], capture_output=True, text=True, check=True).stdout
    for line in out.splitlines():
        r = json.loads(line); meta[r['file']] = r
    # boot logs: which capture boot (face group) saw each runtime file, and compile order
    seen, order = {}, []
    for log in sorted(glob.glob(os.path.join(C, 'raw/harvest/hv*.out'))):
        flags = ''
        for ln in open(log, errors='replace'):
            m = re.search(r'snapgen=(\d+\+\d+)', ln)
            if m and not flags: flags = 'snapgen=' + m.group(1)
            m = re.search(r'\[NGLR\] shdump ([0-9a-f]{16}\.[vf]\.glsl)', ln)
            if m:
                seen.setdefault(m.group(1), set()).add(flags)
                order.append((os.path.basename(log), m.group(1)))
    try:
        from dsc_attr import DSC as D
        dsc = D(DSC)
    except Exception as e:
        print('dsc unavailable:', e, file=sys.stderr); dsc = None
    recs = {}
    os.makedirs(os.path.join(C, 'src'), exist_ok=True)
    for p, prov in files:
        raw = open(p, 'rb').read()
        src = raw.decode('utf-8', 'replace')
        h = hashlib.sha256(raw).hexdigest()
        body = body_of(src).strip()
        bh = hashlib.sha256(body.encode()).hexdigest()
        m = meta[p]
        st = 'f' if m['stage'] == 'fragment' else 'v'
        r = recs.get(h)
        if r is None:
            fw = None
            if dsc:
                for probe in (body[:48], body[len(body)//2: len(body)//2 + 48]):
                    img, off = dsc.image_of(probe.encode())
                    if img: fw = img.split('/')[-1]; break
            exts = re.findall(r'#extension\s+(\w+)\s*:\s*(\w+)', src)
            r = recs[h] = {
                'sha256': h, 'body_sha256': bh, 'stage': m['stage'], 'bytes': len(raw),
                'file': 'src/%s.%s.glsl' % (h[:16], st),
                'framework': fw, 'firmware': 'watchOS 2.2.2 (13V604)',
                'provenance': [], 'capture_boots': [],
                'extensions': [{'name': n, 'behavior': b} for n, b in exts],
                'ngsl_ok': m['ok'], 'ngsl_log': m['log'], 'ngsl_fast': m['fast'], 'phash': m['phash'],
                'ncode': m['ncode'], 'nregs': m['nregs'], 'uses_discard': m['uses_discard'],
                'tex_ops': m['opcount'][71] + m['opcount'][72],
                'attributes': m['attributes'], 'uniforms': m['uniforms'], 'varyings': m['varyings'],
            }
            open(os.path.join(C, r['file']), 'wb').write(raw)
        r['provenance'].append({'kind': prov, 'path': os.path.relpath(p, C)})
        b = os.path.basename(p)
        if b in seen: r['capture_boots'] = sorted(set(r['capture_boots']) | seen[b])
    # same body under several preambles: cross-reference
    bybody = {}
    for r in recs.values(): bybody.setdefault(r['body_sha256'], []).append(r['sha256'])
    for r in recs.values(): r['same_body_as'] = [x for x in bybody[r['body_sha256']] if x != r['sha256']]
    with open(os.path.join(C, 'corpus.jsonl'), 'w') as f:
        for r in sorted(recs.values(), key=lambda r: (r['stage'], r['sha256'])):
            f.write(json.dumps(r, ensure_ascii=False) + '\n')
    # link pairs: a VS shdump immediately followed by an FS shdump in the same boot
    # (Jet compiles VS then FS then links), kept only if every varying the FS uses
    # is written by the VS with the same type. shdump writes a source once per boot,
    # so programs reusing an already-seen shader are not observed here.
    byfile = {os.path.basename(p): hashlib.sha256(open(p, 'rb').read()).hexdigest() for p, k in files if k == 'runtime-shdump'}
    links = []
    for (la, a), (lb, b) in zip(order, order[1:]):
        if la != lb or not a.endswith('.v.glsl') or not b.endswith('.f.glsl'): continue
        V, F = recs[byfile[a]], recs[byfile[b]]
        vv = {(x['name'], x['gltype']) for x in V['varyings']}
        need = [(x['name'], x['gltype']) for x in F['varyings'] if x['used']]
        ok = all(n in vv for n in need)
        links.append({'vs': V['sha256'], 'fs': F['sha256'], 'boot': la, 'evidence': 'compile-order', 'interface_ok': ok,
                      'varyings': [n for n, _ in need]})
    uniq = {(l['vs'], l['fs']): l for l in links}
    with open(os.path.join(C, 'links.jsonl'), 'w') as f:
        for l in uniq.values(): f.write(json.dumps(l) + '\n')
    n_f = sum(r['stage'] == 'fragment' for r in recs.values())
    print('distinct sources %d (fragment %d, vertex %d), distinct ngsl programs %d, link pairs %d (%d interface-ok), compile failures %d' % (
        len(recs), n_f, len(recs) - n_f, len({r['phash'] for r in recs.values()}), len(uniq),
        sum(l['interface_ok'] for l in uniq.values()), sum(not r['ngsl_ok'] for r in recs.values())))
    fw = {}
    for r in recs.values(): fw[r['framework']] = fw.get(r['framework'], 0) + 1
    print('by framework:', fw)

if __name__ == '__main__':
    main()
