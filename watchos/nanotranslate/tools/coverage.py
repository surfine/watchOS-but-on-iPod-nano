#!/usr/bin/env python3
"""Census v2 + translator coverage, per function.

For every function (LC_FUNCTION_STARTS; instruction set from its Thumb bit) of the
selected images: recursive-descent decode, count instruction classes
(nt/classify.py), decide native (Thumb-1 / ARMv6 ARM as is) vs translate, then run
the real translator on it and record success or the reason it refused. No assembly
or linking: this measures what the translator can lower today and what blocks it.

usage: coverage.py OUT.json CACHE [--all | IMAGE_SUBSTR ...] [--file MACHO ...]
"""
import collections, json, multiprocessing as mp, os, re, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
from nt.macho import DyldCache, MachOFile
from nt import xlate
from nt.classify import classify
from nt.replacements import REPLACEMENTS
import hashlib


def norm_reason(r):
    r = re.sub(r"needs \d+ of d16-d31, only \d+ caller-saved D free", "needs >8 free D for d16-d31", r)
    r = re.sub(r"0x[0-9a-f]+", "X", r)
    r = re.sub(r"^X: ", "", r)
    r = re.sub(r"\b[rdsq]\d+\b", "R", r)
    r = re.sub(r"#-?\d+", "#N", r)
    r = re.sub(r"needs \d+ of d16-d31, only \d+ caller-saved D free", "needs >8 free D for d16-d31", r)
    return r[:90]


def cover_image(im, read):
    t = im.section("__TEXT", "__text")
    if not t:
        return None
    raw = [a for a in im.function_starts_raw() if t.addr <= (a & ~1) < t.addr + t.size]
    starts = sorted(a & ~1 for a in raw)
    arm = {a for a in raw if not a & 1}
    dic = im.data_in_code()
    res = {"path": im.path, "functions": 0, "insns": 0, "verdict": collections.Counter(),
           "verdict_insns": collections.Counter(), "classes": collections.Counter(),
           "reasons": collections.Counter(), "reason_insns": collections.Counter(), "arm_functions": 0}
    for k, s in enumerate(starts):
        e = starts[k + 1] if k + 1 < len(starts) else t.addr + t.size
        a_mode = s in arm
        res["functions"] += 1
        res["arm_functions"] += a_mode
        h = hashlib.sha1(read(s, e - s)).hexdigest()
        if h in REPLACEMENTS:
            res["verdict"]["replace"] += 1
            continue
        try:
            insns, _ = xlate.decode_function(read, s, e, dic, a_mode)
        except xlate.Unsupported as ex:
            try:  # hand-written asm sometimes lacks the Thumb bit in LC_FUNCTION_STARTS
                insns, _ = xlate.decode_function(read, s, e, dic, not a_mode)
                a_mode = not a_mode
                res["verdict"]["mode_from_retry"] += 1
            except xlate.Unsupported:
                res["verdict"]["undecodable"] += 1
                res["reasons"][norm_reason(str(ex))] += 1
                continue
        n = len(insns)
        res["insns"] += n
        for i in insns:
            c = classify(i.cs, i.in_it) if not a_mode else ("a32_native" if xlate.arm_native_ok([i]) else classify(i.cs, False))
            res["classes"][c] += 1
        if (xlate.arm_native_ok(insns) if a_mode else xlate.thumb1_native_ok(insns)):
            v = "native_arm" if a_mode else "native_thumb1"
            res["verdict"][v] += 1
            res["verdict_insns"][v] += n
            continue
        try:
            fx = xlate.FunctionXlator(read, s, e, dic, im, set(), lambda a: f"F_{a:x}", arm=a_mode)
            fx.translate(f"F_{s:x}")
            res["verdict"]["translated"] += 1
            res["verdict_insns"]["translated"] += n
        except xlate.Unsupported as ex:
            r = norm_reason(str(ex))
            res["verdict"]["blocked"] += 1
            res["verdict_insns"]["blocked"] += n
            res["reasons"][r] += 1
            res["reason_insns"][r] += n
    return res


_C = None


def _init(p):
    global _C
    _C = DyldCache(p) if p else None


def _work(job):
    kind, ref = job
    if kind == "cache":
        return cover_image(_C.image(ref), _C.read)
    m = MachOFile(ref)
    r = cover_image(m.image, m.read)
    if r:
        r["path"] = ref
    return r


def main():
    out, cpath, *rest = sys.argv[1:]
    files = []
    if "--file" in rest:
        k = rest.index("--file")
        files, rest = rest[k + 1:], rest[:k]
    c = DyldCache(cpath)
    seen, jobs = set(), []
    for a, p in c.image_list:
        if a in seen:
            continue
        if rest == ["--all"] or any(x in p for x in rest):
            seen.add(a)
            jobs.append(("cache", p))
    jobs += [("file", f) for f in files]
    with mp.Pool(min(10, os.cpu_count()), initializer=_init, initargs=(cpath,)) as pool:
        res = [r for r in pool.imap_unordered(_work, jobs, chunksize=1) if r]
    tot = {k: collections.Counter() for k in ("verdict", "verdict_insns", "classes", "reasons", "reason_insns")}
    nf = ni = 0
    for r in res:
        nf += r["functions"]
        ni += r["insns"]
        for k in tot:
            tot[k].update(r[k])
    json.dump({"cache": cpath, "images": sorted(res, key=lambda r: r["path"]),
               "total": {k: dict(v) for k, v in tot.items()}, "functions": nf, "insns": ni},
              open(out, "w"), indent=1)
    print(f"{len(res)} images, {nf:,} functions, {ni:,} decoded instructions")
    print("verdict (functions / instructions):")
    for k, v in tot["verdict"].most_common():
        print(f"  {k:14} {v:>8,} {100 * v / max(nf, 1):6.2f}%   {tot['verdict_insns'][k]:>11,} insns")
    print("instruction classes:")
    for k, v in tot["classes"].most_common():
        print(f"  {k:12} {v:>11,} {100 * v / max(ni, 1):6.2f}%")
    print("top blocking reasons (functions, instructions in them):")
    for k, v in tot["reasons"].most_common(25):
        print(f"  {v:>7,} {tot['reason_insns'][k]:>10,}  {k}")


if __name__ == "__main__":
    main()
