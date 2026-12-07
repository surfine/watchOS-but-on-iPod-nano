#!/usr/bin/env python3
"""Parse N31 CA mach-message instrumentation out of a NanoEmu serial log.

Builds two tables:
  1. contexts   : who created it (pid), option keys from the 40203 OOL plist, ctx id
  2. commits    : every 40002 (pid, size, word[1] = ctx id) matched against the table

Usage: python3 -I tools/ca_msg_table.py run/logs/w2-ca-proto.serial.log
"""
import re
import sys

path = sys.argv[1]
ctx_opts = []          # (lineno, pid, opts_text)
ctx_ids = []           # (lineno, pid, id)
commits = []           # (lineno, pid, size, word1, body_len)

re_ool = re.compile(r'N31 PROTO ool p(\d+) id=40203 desc=\d+ size=(\d+) text=(.*)')
re_ool2 = re.compile(r'N31 OOL40203 addr=([0-9a-f]+) size=(\d+)')
re_r40303 = re.compile(r'N31 R40303: ([0-9a-f ]+)')
re_body = re.compile(r'N31 PROTO body p(\d+) id=40002: ([0-9a-f ]+)')
re_send = re.compile(r'N31 SEND p(\d+) id=40002 size=(\d+)')

pending_opts = None
with open(path, 'r', errors='replace') as fh:
    for i, line in enumerate(fh, 1):
        line = line.rstrip('\n')
        m = re_ool.search(line)
        if m:
            pid, size, text = m.group(1), int(m.group(2)), m.group(3)
            pairs = re.findall(r'<key>([^<]+)</key>\.\.(<[a-z]+>[^<]*</[a-z]+>|<[a-z]+/>)', text)
            opts = ', '.join('%s=%s' % (k, re.sub(r'</?[a-z]+/?>', '', v)) for k, v in pairs)
            pending_opts = (i, pid, size, opts)
            continue
        m = re_r40303.search(line)
        if m:
            words = m.group(1).split()
            # body layout seen: c0385c94 0 0 9d6f 1 c04488c0 9603 110000 0 0 1 <ctxid> 1a
            ctxid = words[-2] if len(words) >= 2 else '?'
            if pending_opts:
                ctx_opts.append(pending_opts + (ctxid,))
                pending_opts = None
            else:
                ctx_opts.append((i, '?', 0, '(no ool dump)', ctxid))
            continue
        m = re_body.search(line)
        if m:
            pid, body = m.group(1), m.group(2).split()
            commits.append((i, pid, len(body) * 4, body[1] if len(body) > 1 else '?', len(body)))
            continue
        m = re_send.search(line)
        if m:
            commits.append((i, m.group(1), int(m.group(2)), None, None))

print('=== contexts (40203 OOL plist -> ctx id from R40303) ===')
known = {}
for i, pid, size, opts, ctxid in ctx_opts:
    known[ctxid] = (pid, opts)
    print('  L%-6d p%-3s plist=%-4d id=%-9s %s' % (i, pid, size, ctxid, opts))

print()
print('=== 40002 commits (word[1] = ctx id) ===')
hit = {}
for i, pid, size, w1, nwords in commits:
    if w1 is None:
        print('  L%-6d p%-3s size=%-5d (no body dump)' % (i, pid, size))
        continue
    tag = known.get(w1, ('?', 'UNKNOWN ctx'))
    hit.setdefault(w1, []).append(size)
    print('  L%-6d p%-3s size=%-5d words=%-3d ctx=%-9s %s' % (i, pid, size, nwords, w1, tag[1]))

print()
print('=== per-context commit summary ===')
for ctxid, (pid, opts) in known.items():
    sizes = hit.get(ctxid, [])
    print('  ctx=%-9s p%-3s commits=%-4d sizes=%s  %s' % (
        ctxid, pid, len(sizes), sorted(set(sizes))[:8], opts))
orphan = {w: s for w, s in hit.items() if w not in known}
if orphan:
    print('  ORPHAN ctx ids (committed but never created in this log):')
    for w, s in orphan.items():
        print('    ctx=%-9s commits=%d sizes=%s' % (w, len(s), sorted(set(s))[:8]))
