#!/usr/bin/env python3
"""Median [N31-HB] figures over t>=T for several serial logs (plain or .gz).
    python3 -I hbcmp.py [--from 300] log ...
"""
import gzip, re, statistics as st, sys, os
R = re.compile(r"\[N31-HB t=(\d+)s\] free=(\d+) act=(\d+) inact=(\d+) wire=(\d+) thr=\d+ z=(\d+)/(\d+)\((\d+)e,0=(\d+),po=(\d+),pi=(\d+)\)")
args = sys.argv[1:]; t0 = 300
if args[:1] == ["--from"]: t0 = int(args[1]); args = args[2:]
print("| run | n | free | active | inactive | wire | stored | same/zero | pool pages | local pool | ratio | po end | pi end | po/s |")
print("|---|---|---|---|---|---|---|---|---|---|---|---|---|---|")
for f in args:
    raw = (gzip.open(f) if f.endswith(".gz") else open(f, "rb")).read().decode("latin-1")
    rows = [tuple(map(int, m.groups())) for m in R.finditer(raw)]
    late = [r for r in rows if r[0] >= t0]
    if not late: print("| %s | 0 |" % f); continue
    m = lambda i: st.median(r[i] for r in late)
    a, b = late[0], late[-1]
    rate = (b[9] - a[9]) / max(1, b[0] - a[0])
    print("| %s | %d | %d | %d | %d | %d | %d | %d | %d | %d | %.2f | %d | %d | %.0f |" % (
        os.path.basename(f).split(".")[0], len(late), m(1), m(2), m(3), m(4), m(5), m(8), m(6), m(6) - m(7),
        m(5) / max(1, m(6)), b[9], b[10], rate))
