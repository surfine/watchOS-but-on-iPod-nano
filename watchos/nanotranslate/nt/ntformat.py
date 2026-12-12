"""The loadable NanoTranslate unit (`*.nt`, WO-10). Spec: docs/NTFORMAT.md.

One file holds what the kernel needs to run translated code next to the shared
cache: the __NT_TEXT bytes (page-aligned, so they can be mapped from the file), the
patch table written over the cache's __TEXT (entry stubs and landing-pad traps),
the slide relocations into __NT_TEXT with a per-page index, the NT->original
reverse table and the trap table. All addresses of the original image are stored
unslid; the loader adds the slide.

write(man, path, uuid)  and  read(path) -> dict  are exact inverses for the parts
a manifest carries (see manifest_view()).
"""
import struct

MAGIC = b"NTX1"
VERSION = 1
HDR = struct.Struct("<4sHHIIIIIIIIIIIIII16s")   # 0x50 bytes
PAGE = 0x1000
KIND_STUB, KIND_PAD_STUB, KIND_TRAP = 0, 1, 2


def _align(n, a):
    return (n + a - 1) & ~(a - 1)


def write(man, path, uuid=bytes(16)):
    text = open(man["blob"], "rb").read()
    assert len(text) == man["size"], "blob size differs from the manifest"
    relocs = sorted(man.get("slide_relocs", []))
    pages = _align(len(text), PAGE) // PAGE
    pidx, k = [], 0
    for i in range(pages + 1):
        while k < len(relocs) and relocs[k] < i * PAGE:
            k += 1
        pidx.append(k)

    patches = bytearray()
    recs = [(s["addr"], KIND_PAD_STUB if s.get("pad") else KIND_STUB, bytes.fromhex(s["bytes"])) for s in man["stubs"]]
    recs += [(t["addr"], KIND_TRAP, bytes.fromhex(t["bytes"])) for t in man.get("traps", [])]
    recs.sort()
    for a, kind, b in recs:
        patches += struct.pack("<IHBB", a, len(b), kind, 0) + b + bytes(_align(len(b), 4) - len(b))

    rev = bytearray()
    for nt, orig, kind in man.get("reverse", []):
        o = orig | 1 if kind == 1 else (0 if kind == 2 else orig)
        rev += struct.pack("<II", nt - man["base"], o)
    traps = b"".join(struct.pack("<II", t["addr"], t["target"]) for t in sorted(man.get("traps", []), key=lambda t: t["addr"]))

    off = HDR.size
    patch_off = off; off += len(patches)
    reloc_off = off; off += 4 * len(relocs)
    page_off = off; off += 4 * len(pidx)
    rev_off = off; off += len(rev)
    trap_off = off; off += len(traps)
    text_off = _align(off, PAGE)
    hdr = HDR.pack(MAGIC, VERSION, HDR.size, man["base"], text_off, len(text),
                   patch_off, len(recs), reloc_off, len(relocs), page_off, pages,
                   rev_off, len(rev) // 8, trap_off, len(traps) // 8, 0, uuid)
    with open(path, "wb") as f:
        f.write(hdr + patches + struct.pack(f"<{len(relocs)}I", *relocs) + struct.pack(f"<{len(pidx)}I", *pidx)
                + rev + traps)
        f.write(bytes(text_off - f.tell()))
        f.write(text)
    return text_off + len(text)


def read(path):
    b = open(path, "rb").read()
    (magic, ver, hsize, base, text_off, text_size, patch_off, patch_n, reloc_off, reloc_n, page_off, pages,
     rev_off, rev_n, trap_off, trap_n, _flags, uuid) = HDR.unpack_from(b, 0)
    assert magic == MAGIC and ver == VERSION, f"not an NT unit: {magic!r} v{ver}"
    patches, p = [], patch_off
    for _ in range(patch_n):
        a, n, kind, _r = struct.unpack_from("<IHBB", b, p)
        patches.append((a, kind, b[p + 8:p + 8 + n]))
        p += 8 + _align(n, 4)
    relocs = list(struct.unpack_from(f"<{reloc_n}I", b, reloc_off))
    pidx = list(struct.unpack_from(f"<{pages + 1}I", b, page_off))
    rev = []
    for k in range(rev_n):
        nt, o = struct.unpack_from("<II", b, rev_off + 8 * k)
        kind = 2 if o == 0 else (1 if o & 1 else 0)
        rev.append([base + nt, o & ~1, kind])
    traps = [struct.unpack_from("<II", b, trap_off + 8 * k) for k in range(trap_n)]
    return {"base": base, "uuid": uuid, "text": b[text_off:text_off + text_size], "text_off": text_off,
            "patches": patches, "relocs": relocs, "page_index": pidx, "reverse": rev, "traps": traps}


def manifest_view(u):
    """The manifest fields rebuilt from a read() unit, in the manifest's own shapes."""
    stubs, traps = [], []
    by_target = dict(u["traps"])
    for a, kind, data in u["patches"]:
        if kind == KIND_TRAP:
            traps.append({"addr": a, "target": by_target[a], "bytes": data.hex()})
        else:
            s = {"addr": a, "bytes": data.hex()}
            if kind == KIND_PAD_STUB:
                s["pad"] = True
            stubs.append(s)
    return {"base": u["base"], "size": len(u["text"]), "stubs": stubs, "traps": traps,
            "slide_relocs": u["relocs"], "reverse": u["reverse"]}


def lookup_reverse(rev, pc):
    """Original address for an NT pc: the last row at or below it (None outside)."""
    import bisect
    k = bisect.bisect_right([r[0] for r in rev], pc) - 1
    if k < 0:
        return None
    return rev[k]


def apply_page_relocs(u, page, data, slide):
    """What the pager does on a fault of __NT_TEXT page `page`: += slide on each
    relocated word of that page (data = the page's file bytes)."""
    data = bytearray(data)
    for k in range(u["page_index"][page], u["page_index"][page + 1]):
        o = u["relocs"][k] - page * PAGE
        v = struct.unpack_from("<I", data, o)[0]
        struct.pack_into("<I", data, o, (v + slide) & 0xFFFFFFFF)
    return bytes(data)
