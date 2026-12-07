#!/usr/bin/env python3
"""Resolve N31-USTACK lines from a boot log against the dyld shared cache.

Usage: python3 -I resolve_ustack.py <clean-serial.log> <dyld_shared_cache> <split-dir> [--threads N] [--all]

Prints one block per (thread, syscall) sample: Thumb return-address candidates
mapped to image + nearest exported symbol.  Stale data words are unavoidable
with a stack scan, so read each block as "which code is on this thread's stack".
"""
import re
import subprocess
import sys
from pathlib import Path

args = sys.argv[1:]
limit = 14
if "--threads" in args:
    limit = int(args[args.index("--threads") + 1])
    del args[args.index("--threads"): args.index("--threads") + 2]
show_even = "--all" in args
args = [a for a in args if a != "--all"]
log, cache, split = args

text = Path(log).read_bytes().decode("latin1")
m = re.search(r"slide=0x([0-9a-f]+)", text)
slide = m.group(1) if m else "0"
lines = re.findall(r"N31-USTACK p\d+\(\S+\) t[0-9a-f]+ \S+ pc=[0-9a-f]+ lr=[0-9a-f]+ sp=[0-9a-f]+:[^\n]*", text)
seen = set()
samples = []
for line in lines:
    head, _, body = line.partition(":")
    key = (re.search(r"t[0-9a-f]+ \S+", head).group(0), re.search(r"sp=[0-9a-f]+", head).group(0))
    if key in seen:
        continue
    seen.add(key)
    addrs = [(int(a, 16), even) for a, even in re.findall(r"\+\d+:([0-9a-f]+)(\(e\))?", body)]
    if show_even:
        pick = [a for a, _ in addrs][:limit]
    else:
        pick = [a for a, even in addrs if not even][:limit]
    samples.append((head, pick))

flat = sorted({a for _, pick in samples for a in pick})
out = subprocess.run([sys.executable, "-I", str(Path(__file__).with_name("dsc_where.py")), cache, split,
                      "--slide", slide] + [f"{a:x}" for a in flat], capture_output=True, text=True).stdout
where = {}
for row in out.splitlines():
    parts = row.split(None, 2)
    if len(parts) >= 2:
        where[int(parts[0], 16)] = parts[1] + (("  " + parts[2]) if len(parts) > 2 else "")

for head, pick in samples:
    print(head)
    for i, a in enumerate(pick):
        print(f"    {i:2} {a:08x} {where.get(a, '?')}")
