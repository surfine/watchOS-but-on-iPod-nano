#!/usr/bin/env python3
"""Map NanoEmu block counts below the shared cache (NTB_LO=0 NTB_HI=0x20000000) onto
standalone Mach-O executables and dyld.

Each process gets its own ASLR offset (xnu mach_loader.c: random() % 256 pages, applied to
the PIE executable and to dyld alike), and the plugin does not know which process ran a
block. So per image we score every candidate slide 0..255 pages by how much execution
lands exactly on one of the image's LC_FUNCTION_STARTS, keep the slides that clearly
stand out, then attribute each block to the (image, slide) whose function contains it.
Blocks that fit several candidates go to the highest-scoring one and are counted as
ambiguous; blocks that fit none are reported as unattributed.

usage: hotspots_main.py BLOCKS.tsv OUT.json MACHO [MACHO...] [--top=N] [--slide=NAME:0xSLIDE ...]
  --slide adds a slide candidate for an image by file name (e.g. a dylib found by a
  block-decode search), on top of the automatic ones.
"""
import bisect, collections, hashlib, json, os, subprocess, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from nt.macho import MachOFile
from nt import xlate
from nt.replacements import REPLACEMENTS
from coverage import norm_reason

args = [a for a in sys.argv[1:] if not a.startswith("--")]
hints = collections.defaultdict(list)
for a in sys.argv[1:]:
    if a.startswith("--slide="):
        nm, sl = a[8:].split(":")
        hints[nm].append(int(sl, 16))
top = int(next((a.split("=")[1] for a in sys.argv[1:] if a.startswith("--top=")), "40"))
tsv, out, paths = args[0], args[1], args[2:]
PAGE = 0x1000

blocks = []
for line in open(tsv):
    pc, n, cnt, size = line.split("\t")
    blocks.append((int(pc, 16), int(n), int(cnt), int(size)))
total = sum(n * c for _, n, c, _ in blocks)
weight_at = collections.Counter()
for pc, n, c, _ in blocks:
    weight_at[pc & ~1] += n * c


class Img:
    def __init__(self, path):
        self.path, self.name = path, os.path.basename(path)
        self.mf = MachOFile(path)
        t = self.mf.image.section("__TEXT", "__text")
        self.lo, self.hi = t.addr, t.addr + t.size
        raw = [a for a in self.mf.image.function_starts_raw() if self.lo <= (a & ~1) < self.hi]
        self.starts = sorted(a & ~1 for a in raw)
        self.arm = {a for a in raw if not a & 1}
        self.startset = set(self.starts)
        self._syms = None

    def func(self, a):
        k = bisect.bisect_right(self.starts, a) - 1
        if k < 0 or not (self.lo <= a < self.hi):
            return None
        e = self.starts[k + 1] if k + 1 < len(self.starts) else self.hi
        return (self.starts[k], e) if a < e else None

    def sym(self, a):
        if self._syms is None:
            o = subprocess.run(["nm", "-arch", "armv7k", self.path], capture_output=True, text=True).stdout
            self._syms = {}
            for line in o.splitlines():
                p = line.split()
                if len(p) == 3 and p[1] in "tT":
                    self._syms.setdefault(int(p[0], 16) & ~1, p[2])
        return self._syms.get(a) or f"{self.name}+{a:#x}"


from capstone import Cs, CS_ARCH_ARM, CS_MODE_ARM, CS_MODE_THUMB, CS_GRP_JUMP, CS_GRP_CALL, CS_GRP_RET
from capstone.arm import ARM_REG_PC
_md = {m: Cs(CS_ARCH_ARM, m) for m in (CS_MODE_ARM, CS_MODE_THUMB)}
for _m in _md.values():
    _m.detail = True
_end_cache = {}


def _is_cf(i):
    if i.mnemonic.startswith(("svc", "udf", "bkpt", "cbz", "cbnz", "tbb", "tbh", "it")):
        return True
    if i.group(CS_GRP_JUMP) or i.group(CS_GRP_CALL) or i.group(CS_GRP_RET):
        return True
    try:
        return ARM_REG_PC in i.regs_access()[1]
    except Exception:
        return "pc" in i.op_str.split(",")[0]


def block_fits(im, a, n, size, arm):
    """Decoding [a, a+size) of im gives exactly n instructions ending in control flow
    (or QEMU's TB size cap). A wrong slide almost never satisfies both."""
    key = ("fit", im.path, a, n, size, arm)
    if key in _end_cache:
        return _end_cache[key]
    ok = False
    try:
        ins = list(_md[CS_MODE_ARM if arm else CS_MODE_THUMB].disasm(im.mf.read(a, size), a))
        ok = (len(ins) == n and sum(i.size for i in ins) == size and (_is_cf(ins[-1]) or n >= 512))
    except Exception:
        ok = False
    _end_cache[key] = ok
    return ok


def ends_in_cf(im, a, size, arm):
    """Does the block [a, a+size) of image im end in a control-flow instruction
    (where QEMU closes a TB)? With a wrong slide this is usually false."""
    key = (im.path, a, size, arm)
    if key in _end_cache:
        return _end_cache[key]
    ok = False
    try:
        if arm:
            b = im.mf.read(a + size - 4, 4)
            ok = any(_is_cf(i) for i in _md[CS_MODE_ARM].disasm(b, a + size - 4))
        else:
            for w in (2, 4):
                b = im.mf.read(a + size - w, w)
                ins = list(_md[CS_MODE_THUMB].disasm(b, a + size - w))
                if len(ins) == 1 and ins[0].size == w and _is_cf(ins[0]):
                    ok = True
                    break
    except Exception:
        ok = False
    _end_cache[key] = ok
    return ok


imgs = [Img(p) for p in paths]
cands = []  # (score, img, slide)
for im in imgs:
    scores = []
    if im.lo >= 0x1000:  # executable / dyld: ASLR offset is at most 256 pages
        slides = [k * PAGE for k in range(256)]
    else:  # a dylib linked at 0 (e.g. the shim) goes wherever dyld put it: vote for slides
        votes = collections.Counter()
        for a in im.starts:
            for pc in weight_at:
                d = pc - a
                if d >= 0 and not d % PAGE:
                    votes[d] += 1
        slides = [d for d, _ in votes.most_common(64)] + [0x7fff000 + k * PAGE for k in range(32)]
    for s in slides:
        sc = sum(weight_at.get(a + s, 0) for a in im.starts)
        scores.append((sc, s))
    scores.sort(reverse=True)
    best = scores[0][0]
    med = scores[len(scores) // 2][0]
    for sc, s in scores[:32]:
        if sc > 0 and sc >= 0.002 * best and sc > 20 * max(med, 1):
            cands.append((sc, im, s))
    for s in hints.get(im.name, []):
        if not any(c[1] is im and c[2] == s for c in cands):
            cands.append((sum(weight_at.get(a + s, 0) for a in im.starts), im, s))
cands.sort(key=lambda x: -x[0])

per_fn = collections.Counter()
fn_owner = {}
per_img = collections.Counter()
unattr = ambiguous = 0
for pc, n, c, size in blocks:
    w = n * c
    hits = []
    for sc, im, s in cands:
        f = im.func((pc & ~1) - s)
        if f and (pc & ~1) - s + size <= f[1] and block_fits(im, (pc & ~1) - s, n, size, f[0] in im.arm):
            hits.append((im, s, f))
    if not hits:
        unattr += w
        continue
    if len({(h[0].path, h[2][0]) for h in hits}) > 1:  # candidates disagree on the function
        ambiguous += w
    im, s, f = hits[0]
    key = (im.path, f[0])
    per_fn[key] += w
    fn_owner[key] = (im, f)
    per_img[im.name] += w


def verdict(im, f):
    s, e = f
    arm = s in im.arm
    code = im.mf.read(s, e - s)
    if hashlib.sha1(code).hexdigest() in REPLACEMENTS:
        return "replace", None
    dic = im.mf.image.data_in_code()
    rd = im.mf.read
    try:
        insns, _ = xlate.decode_function(rd, s, e, dic, arm)
    except xlate.Unsupported:
        try:
            insns, _ = xlate.decode_function(rd, s, e, dic, not arm)
            arm = not arm
        except xlate.Unsupported as ex:
            return "undecodable", norm_reason(str(ex))
    if xlate.arm_native_ok(insns) if arm else xlate.thumb1_native_ok(insns):
        return ("native_arm" if arm else "native_thumb1"), None
    try:
        xlate.FunctionXlator(rd, s, e, dic, im.mf.image, set(), lambda a: f"F_{a:x}", arm=arm).translate("F")
        return "translated", None
    except xlate.Unsupported as ex:
        return "blocked", norm_reason(str(ex))
    except Exception as ex:  # keep going on tool errors, but say so
        return "tool_error", type(ex).__name__ + ": " + str(ex)[:80]


attributed = total - unattr
dyn_v, dyn_reason = collections.Counter(), collections.Counter()
res = {"total_dyn_insns_in_window": total, "unattributed": unattr, "ambiguous": ambiguous,
       "note": "ambiguous = blocks whose verified candidates name different functions; attributed to the highest-scoring slide",
       "slides": [{"image": im.name, "slide": s, "score": sc} for sc, im, s in cands],
       "per_image": per_img.most_common(), "top": []}
cum = 0
for k, (key, w) in enumerate(per_fn.most_common()):
    im, f = fn_owner[key]
    v, why = verdict(im, f)
    dyn_v[v] += w
    if why:
        dyn_reason[why] += w
    cum += w
    if k < 400:
        res["top"].append({"image": im.name, "addr": f[0], "name": im.sym(f[0]), "dyn_insns": w,
                           "share": w / total, "cum": cum / total, "verdict": v, "why": why})
res["dynamic_verdict"] = dict(dyn_v)
res["dynamic_blocking_reasons"] = dyn_reason.most_common(30)
json.dump(res, open(out, "w"), indent=1)

print(f"{len(blocks):,} blocks, {total:,} dynamic instructions in [NTB_LO, NTB_HI); "
      f"attributed {attributed / total:.2%}, unattributed {unattr / total:.2%}, ambiguous {ambiguous / total:.2%}")
print("slides kept (image, slide, score):")
for sc, im, s in cands:
    print(f"  {im.name:28} {s:#08x} {sc:,}")
print("per image:")
for name, w in per_img.most_common():
    print(f"  {name:28} {w / total:7.2%}")
print("verdict (share of all dynamic instructions in the window):")
for v, w in dyn_v.most_common():
    print(f"  {v:14} {w / total:7.2%}")
print("blocking reasons:")
for why, w in dyn_reason.most_common(12):
    print(f"  {w / total:7.2%}  {why[:100]}")
print("hottest functions:")
for r in res["top"][:top]:
    print(f"  {r['share']:6.2%} cum {r['cum']:6.2%}  {r['verdict']:13} {r['image'][:20]:20} {r['name'][:60]}"
          + (f"  [{r['why']}]" if r["why"] else ""))
