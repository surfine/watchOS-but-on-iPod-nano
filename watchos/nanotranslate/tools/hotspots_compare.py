#!/usr/bin/env python3
"""Compare several hotspots-*.json (tools/hotspots.py output) across scenarios:
verdict mix, top-N functions, top blocking reasons.

usage: hotspots_compare.py TAG=results/hotspots-X.json [TAG=...] [--top N]
"""
import json, sys

top = 15
args = []
for a in sys.argv[1:]:
    if a.startswith("--top="):
        top = int(a.split("=")[1])
    else:
        args.append(a.split("=", 1))
runs = [(t, json.load(open(p))) for t, p in args]

print("== verdict mix (share of dynamic instructions in the window)")
verdicts = sorted({v for _, r in runs for v in r["dynamic_verdict"]})
print(f"{'':14}" + "".join(f"{t:>12}" for t, _ in runs))
for v in verdicts:
    print(f"{v:14}" + "".join(f"{r['dynamic_verdict'].get(v, 0) / r['total_dyn_insns_in_window']:12.2%}" for _, r in runs))
print(f"{'dyn insns':14}" + "".join(f"{r['total_dyn_insns_in_window'] / 1e9:11.2f}G" for _, r in runs))
print(f"{'functions':14}" + "".join(f"{r['functions_executed']:12,}" for _, r in runs))
print(f"{'outside text':14}" + "".join(f"{r['outside_cache_text'] / r['total_dyn_insns_in_window']:12.2%}" for _, r in runs))

print(f"\n== top {top} functions per scenario (share, verdict)")
sets = {}
for t, r in runs:
    print(f"-- {t}")
    for x in r["top"][:top]:
        print(f"  {x['share']:6.2%} {x['verdict']:13} {x['image'][:22]:22} {x['name'][:60]}" + (f" [{x['why']}]" if x["why"] else ""))
    sets[t] = {x["name"] for x in r["top"][:top]}
names = [t for t, _ in runs]
base = names[0]
for t in names[1:]:
    common = sets[base] & sets[t]
    print(f"top-{top} overlap {base} vs {t}: {len(common)}/{top}")

print("\n== top blocking reasons (share of dynamic instructions)")
for t, r in runs:
    tot = r["total_dyn_insns_in_window"]
    print(f"-- {t}")
    for why, w in r["dynamic_blocking_reasons"][:8]:
        print(f"  {w / tot:6.2%}  {why[:90]}")

print("\n== per image (top 6)")
for t, r in runs:
    tot = r["total_dyn_insns_in_window"]
    print(f"-- {t}: " + ", ".join(f"{p.split('/')[-1]} {w / tot:.1%}" for p, w in r["per_image"][:6]))
