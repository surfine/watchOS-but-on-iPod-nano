#!/usr/bin/env python3
"""Map NanoEmu execution counts (tools/qemu-plugin ntblocks TSV) onto
dyld-shared-cache functions, and say how much of what really runs the translator
already handles.

usage: hotspots.py CACHE BLOCKS.tsv SLIDE OUT.json [TOP]
  SLIDE  the boot's shared-region slide (kernel log: shared_region_map_and_slide_np slide=)
"""
import bisect, collections, hashlib, json, os, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
from nt.macho import DyldCache
from nt import xlate
from nt.classify import classify
from nt.replacements import REPLACEMENTS
from coverage import norm_reason

cache = DyldCache(sys.argv[1])
slide = int(sys.argv[3], 0)
top = int(sys.argv[5]) if len(sys.argv) > 5 else 300
blocks = []
for line in open(sys.argv[2]):
    pc, n, cnt, size = line.split("\t")
    blocks.append((int(pc, 16) - slide, int(n), int(cnt), int(size)))

# function index over every image's __text
fstarts, finfo = [], {}
for im in cache.images():
    t = im.section("__TEXT", "__text")
    if not t:
        continue
    raw = [a for a in im.function_starts_raw() if t.addr <= (a & ~1) < t.addr + t.size]
    ss = sorted(a & ~1 for a in raw)
    arm = {a for a in raw if not a & 1}
    for k, s in enumerate(ss):
        e = ss[k + 1] if k + 1 < len(ss) else t.addr + t.size
        finfo[s] = (e, s in arm, im)
        fstarts.append(s)
fstarts.sort()
syms = {}

total = sum(n * c for _, n, c, _ in blocks)
per_fn = collections.Counter()
per_img = collections.Counter()
outside = 0
fn_blocks = collections.defaultdict(list)
for pc, n, c, size in blocks:
    k = bisect.bisect_right(fstarts, pc) - 1
    if k < 0 or pc >= finfo[fstarts[k]][0]:
        outside += n * c
        continue
    s = fstarts[k]
    per_fn[s] += n * c
    per_img[finfo[s][2].path] += n * c
    fn_blocks[s].append((pc, size, c))


def verdict(s):
    e, arm, im = finfo[s]
    if hashlib.sha1(cache.read(s, e - s)).hexdigest() in REPLACEMENTS:
        return "replace", None
    dic = im.data_in_code()
    try:
        insns, _ = xlate.decode_function(cache.read, s, e, dic, arm)
    except xlate.Unsupported:
        try:
            insns, _ = xlate.decode_function(cache.read, s, e, dic, not arm)
            arm = not arm
        except xlate.Unsupported as ex:
            return "undecodable", norm_reason(str(ex))
    if xlate.arm_native_ok(insns) if arm else xlate.thumb1_native_ok(insns):
        return ("native_arm" if arm else "native_thumb1"), None
    try:
        xlate.FunctionXlator(cache.read, s, e, dic, im, set(), lambda a: f"F_{a:x}", arm=arm).translate("F")
        return "translated", None
    except xlate.Unsupported as ex:
        return "blocked", norm_reason(str(ex))


def name(s):
    im = finfo[s][2]
    if im.path not in syms:
        syms[im.path] = cache.symbols(im)
    return syms[im.path].get(s) or f"{im.path.split('/')[-1]}+{s:#x}"


ranked = per_fn.most_common()
res = {"total_dyn_insns_in_window": total, "outside_cache_text": outside, "functions_executed": len(per_fn),
       "blocks": len(blocks), "slide": slide, "top": []}
dyn_v = collections.Counter()
dyn_reason = collections.Counter()
cls = collections.Counter()
cum = 0
for k, (s, w) in enumerate(ranked):
    v, why = verdict(s)
    dyn_v[v] += w
    if why:
        dyn_reason[why] += w
    cum += w
    if k < top:
        res["top"].append({"addr": s, "name": name(s), "image": finfo[s][2].path.split("/")[-1],
                           "dyn_insns": w, "share": w / total, "cum": cum / total, "verdict": v, "why": why})
    # dynamic instruction-class mix from the executed blocks (weight = executions)
    e, arm, im = finfo[s]
    for pc, size, c in fn_blocks[s]:
        try:
            md = xlate.Cs(xlate.CS_ARCH_ARM, xlate.CS_MODE_ARM if arm else xlate.CS_MODE_THUMB)
            md.detail = True
            for i in md.disasm(cache.read(pc, size), pc):
                cls[classify(i, False)] += c
        except Exception:
            pass
res["dynamic_verdict"] = dict(dyn_v)
res["dynamic_blocking_reasons"] = dyn_reason.most_common(30)
res["dynamic_classes"] = dict(cls)
res["per_image"] = per_img.most_common(40)
json.dump(res, open(sys.argv[4], "w"), indent=1)

print(f"{len(blocks):,} blocks, {total:,} dynamic instructions in the window; "
      f"{outside / total:.2%} outside cache __text; {len(per_fn):,} cache functions executed")
for v, w in dyn_v.most_common():
    print(f"  {v:14} {w / total:7.2%} of dynamic instructions")
print("hottest functions:")
for r in res["top"][:40]:
    print(f"  {r['share']:6.2%} cum {r['cum']:6.2%}  {r['verdict']:13} {r['image'][:22]:22} {r['name'][:60]}"
          + (f"  [{r['why']}]" if r["why"] else ""))
n90 = next((k for k, r in enumerate(res["top"]) if r["cum"] >= 0.9), None)
print(f"functions to reach 50%: {next(k for k, r in enumerate(res['top']) if r['cum'] >= 0.5) + 1}, 90%: "
      f"{(n90 + 1) if n90 is not None else '>' + str(top)}")
print("dynamic blocking reasons:")
for r, w in dyn_reason.most_common(12):
    print(f"  {w / total:7.3%}  {r}")
ct = sum(cls.values())
print("dynamic instruction classes:", ", ".join(f"{k} {v / ct:.2%}" for k, v in cls.most_common()))
print("per image:", ", ".join(f"{p.split('/')[-1]} {w / total:.1%}" for p, w in per_img.most_common(12)))
