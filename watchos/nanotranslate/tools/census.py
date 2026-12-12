#!/usr/bin/env python3
"""ISA census of armv7k code: what ARMv6 translation each instruction needs.

Decodes every function (LC_FUNCTION_STARTS) of each selected image in Thumb mode,
skipping LC_DATA_IN_CODE ranges, and counts instructions per class (nt/classify.py)
and per mnemonic. Pattern from tiann/iDroid fw/isa_census.py (mask counts over
executable mappings), made decode-based because Thumb-2 is variable length.

usage: census.py OUT.json CACHE [--all | IMAGE_SUBSTR ...] [--file MACHO ...]
"""
import json, sys, os, collections, multiprocessing as mp
sys.path.insert(0, os.path.join(os.path.dirname(__file__), ".."))
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB
from nt.macho import DyldCache, MachOFile
from nt.classify import classify


def census_image(im, read):
    md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)
    md.detail = True
    classes = collections.Counter()
    mnems = collections.Counter()
    mn_class = {}
    fstarts = im.function_starts()
    dic = sorted(im.data_in_code())
    text = [s for s in im.exec_sections() if s.name == "__text"]
    if not text:
        return None
    t = text[0]
    tend = t.addr + t.size
    starts = [a for a in fstarts if t.addr <= a < tend] or [t.addr]
    bounds = starts + [tend]
    n_insn = 0
    bad = 0
    in_it_total = 0
    for i in range(len(starts)):
        a, e = bounds[i], bounds[i + 1]
        code = read(a, e - a)
        pos = a
        it_left = 0
        while pos < e:
            # skip data in code
            skip = None
            for ds, de, k in dic:
                if ds <= pos < de:
                    skip = de
                    break
            if skip:
                pos = skip + (skip & 1)
                it_left = 0
                continue
            nxt = min([ds for ds, de, k in dic if ds > pos] + [e])
            got = False
            for insn in md.disasm(code[pos - a:nxt - a], pos):
                got = True
                in_it = it_left > 0
                c = classify(insn, in_it)
                if c == "it":
                    it_left = len(insn.mnemonic) - 1
                elif it_left:
                    it_left -= 1
                    in_it_total += 1
                classes[c] += 1
                mnems[insn.mnemonic] += 1
                mn_class[c + " " + insn.mnemonic] = mn_class.get(c + " " + insn.mnemonic, 0) + 1
                n_insn += 1
                pos = insn.address + insn.size
            if pos < nxt:  # undecodable halfword
                bad += 1
                pos += 2
                it_left = 0
    return {"path": im.path, "text_bytes": t.size, "functions": len(starts),
            "insns": n_insn, "undecodable_halfwords": bad, "in_it": in_it_total,
            "classes": dict(classes), "mnemonics": dict(mnems), "class_mnemonic": mn_class}


_CACHE = None


def _work(arg):
    kind, ref = arg
    if kind == "cache":
        im = _CACHE.image(ref)
        return census_image(im, _CACHE.read)
    m = MachOFile(ref)
    r = census_image(m.image, m.read)
    if r:
        r["path"] = ref
    return r


def _init(cpath):
    global _CACHE
    _CACHE = DyldCache(cpath)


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
        if rest == ["--all"] or any(s in p for s in rest):
            seen.add(a)
            jobs.append(("cache", p))
    jobs += [("file", f) for f in files]
    with mp.Pool(min(10, os.cpu_count()), initializer=_init, initargs=(cpath,)) as pool:
        res = [r for r in pool.imap_unordered(_work, jobs) if r]
    tot = collections.Counter()
    for r in res:
        tot.update(r["classes"])
    json.dump({"cache": cpath, "images": sorted(res, key=lambda r: r["path"]), "total": dict(tot)}, open(out, "w"), indent=1)
    n = sum(tot.values())
    print(f"{len(res)} images, {n:,} instructions")
    for k, v in tot.most_common():
        print(f"  {k:12} {v:>11,}  {100 * v / n:6.2f}%")


if __name__ == "__main__":
    main()
