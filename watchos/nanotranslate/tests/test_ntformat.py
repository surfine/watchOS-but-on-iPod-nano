#!/usr/bin/env python3
"""WO-10: every build/*.nt read back must rebuild its manifest exactly: stub and
trap bytes at the same addresses, the slide relocations, the reverse table, and
__NT_TEXT identical to the blob (same size). Also checks the per-page relocation
index against a whole-blob relocation at a test slide.
usage: test_ntformat.py build/libz.json [...]"""
import json, os, struct, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
from nt import ntformat
from nt.difftest import load_manifest

fails = 0
for mp in sys.argv[1:]:
    man = json.load(open(mp))
    u = ntformat.read(man["ntfile"])
    v = ntformat.manifest_view(u)
    blob = open(man["blob"], "rb").read()
    bad = []
    if u["text"] != blob or v["size"] != man["size"] or len(u["text"]) != len(blob):
        bad.append("text")
    for k in ("base", "stubs", "traps", "slide_relocs", "reverse"):
        if v[k] != man.get(k, []):
            bad.append(k)
    if u["text_off"] % ntformat.PAGE:
        bad.append("text not page aligned")
    # pager view (per-page relocation) == loader view (whole blob), slide 0xadc8000
    slide = 0xadc8000
    _, whole, _ = load_manifest(man, slide=slide)
    paged = b"".join(ntformat.apply_page_relocs(u, i, u["text"][i * 4096:(i + 1) * 4096], slide)
                     for i in range(len(u["page_index"]) - 1))
    if paged != whole:
        bad.append("page relocation")
    size = os.path.getsize(man["ntfile"])
    print(f"{'FAIL' if bad else 'ok  '} {os.path.basename(man['ntfile'])}: {size} bytes, text {len(blob)} "
          f"@{u['text_off']:#x}, {len(u['patches'])} patches ({len(v['traps'])} traps), "
          f"{len(u['relocs'])} slide relocs, {len(u['reverse'])} reverse rows" + (f"  {bad}" if bad else ""))
    fails += bool(bad)
print(f"ntformat: {len(sys.argv) - 1 - fails}/{len(sys.argv) - 1} read back identical")
sys.exit(1 if fails else 0)
