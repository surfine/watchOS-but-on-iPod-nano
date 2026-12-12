#!/usr/bin/env python3
"""Landing pads of whole images and what would go over each one if every function
holding pads were translated (WO-09): entry stub, trap (no room for a stub) or
conflict (the pad lies inside the start stub or an earlier pad's stub/trap).

usage: lsda_report.py CACHE IMAGE [IMAGE ...]     e.g. libc++abi.dylib libc++.1.dylib
"""
import bisect, os, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
from nt.macho import DyldCache
from nt import lsda

cache = DyldCache(sys.argv[1])
for name in sys.argv[2:]:
    im = cache.image(name)
    t = im.section("__TEXT", "__text")
    fs = im.function_starts()
    arm = im.arm_mode_starts()
    syms = cache.symbols(im)
    pads = lsda.landing_pads(im)
    count = {"stub": 0, "trap": 0, "conflict": 0}
    rows = []
    for f, ps in sorted(pads.items()):
        k = bisect.bisect_right(fs, f)
        end = fs[k] if k < len(fs) else t.addr + t.size
        how = lsda.place_pads(f, end, f in arm, ps)
        for p, h in sorted(how.items()):
            count[h] += 1
            if h != "stub":
                nxt = [q for q in ps if q > p]
                gap = (min(nxt[0], end) if nxt else end) - p
                rows.append(f"  {h:8} pad {p:#x} in {syms.get(f, hex(f))} (+{p - f:#x}); room {gap} bytes, "
                            f"stub needs {lsda.stub_len(p, f in arm)}")
    print(f"{im.path}: {len(lsda.lsda_index(im))} LSDAs, {len(pads)} functions with landing pads, "
          f"{sum(map(len, pads.values()))} pads -> {count}")
    print(*rows, sep="\n") if rows else None
