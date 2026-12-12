"""C++ exception landing pads of one Mach-O image (WO-09).

The unwinder (libunwind + the personality routine) finds a frame's LSDA through
the function's unwind info, walks the LSDA call-site table with the frame's PC and
then resumes at  lpstart + landing_pad  -- an address inside the *original*
function. A translated function never runs its original bytes, so every landing
pad of a translated function needs an entry stub (or a trap) at that address.

Where the LSDAs are:
  * __TEXT,__unwind_info (compact unwind): the LSDA index array, pairs of
    (function offset, LSDA offset), both relative to the image's mach header;
  * __TEXT,__eh_frame: FDEs with an 'L' augmentation (functions that use DWARF
    unwind). Their LSDA pointer is in the FDE augmentation data.

landing_pads(image) -> {function start (bit 0 clear): sorted [landing pad addresses]}
"""
import struct

DW_EH_PE_omit = 0xFF


def _uleb(b, i):
    v = s = 0
    while True:
        c = b[i]; i += 1
        v |= (c & 0x7F) << s; s += 7
        if c < 0x80:
            return v, i


def _sleb(b, i):
    v = s = 0
    while True:
        c = b[i]; i += 1
        v |= (c & 0x7F) << s; s += 7
        if c < 0x80:
            if c & 0x40:
                v -= 1 << s
            return v, i


def _enc(b, i, enc, addr_of_field):
    """Read one DW_EH_PE-encoded value at b[i]; addr_of_field is its VM address."""
    if enc == DW_EH_PE_omit:
        return None, i
    fmt = enc & 0x0F
    if fmt == 0x00 or fmt == 0x03:   # absptr / udata4 (32-bit target)
        v = struct.unpack_from("<I", b, i)[0]; i += 4
    elif fmt == 0x0B:
        v = struct.unpack_from("<i", b, i)[0]; i += 4
    elif fmt == 0x02:
        v = struct.unpack_from("<H", b, i)[0]; i += 2
    elif fmt == 0x0A:
        v = struct.unpack_from("<h", b, i)[0]; i += 2
    elif fmt == 0x01:
        v, i = _uleb(b, i)
    elif fmt == 0x09:
        v, i = _sleb(b, i)
    else:
        raise ValueError(f"DW_EH_PE format {enc:#x}")
    app = enc & 0x70
    if app == 0x10:   # pcrel
        v += addr_of_field
    elif app not in (0x00,):
        raise ValueError(f"DW_EH_PE application {enc:#x}")
    return v & 0xFFFFFFFF, i


def lsda_index(image):
    """[(function start, LSDA address)] from compact unwind and eh_frame."""
    out = {}
    ui = image.section("__TEXT", "__unwind_info")
    if ui and ui.size >= 28:
        b = image.read(ui.addr, ui.size)
        ver, ce_off, ce_n, pe_off, pe_n, ix_off, ix_n = struct.unpack_from("<7I", b, 0)
        if ver == 1 and ix_n:
            first = struct.unpack_from("<3I", b, ix_off)[2]
            last = struct.unpack_from("<3I", b, ix_off + 12 * (ix_n - 1))[2]
            for o in range(first, last, 8):
                fo, lo = struct.unpack_from("<II", b, o)
                out[(image.addr + fo) & ~1] = image.addr + lo
    eh = image.section("__TEXT", "__eh_frame")
    if eh and eh.size:
        out.update(_eh_frame_lsdas(image.read(eh.addr, eh.size), eh.addr))
    return sorted(out.items())


def _eh_frame_lsdas(b, base):
    cies = {}
    out = {}
    i = 0
    while i + 4 <= len(b):
        ln = struct.unpack_from("<I", b, i)[0]
        if ln == 0:
            break
        rec, nxt = i + 4, i + 4 + ln
        cid = struct.unpack_from("<I", b, rec)[0]
        if cid == 0:   # CIE
            p = rec + 5
            aug = b[p:b.index(b"\0", p)].decode(); p += len(aug) + 1
            _, p = _uleb(b, p); _, p = _sleb(b, p); _, p = _uleb(b, p)
            info = {"aug": aug, "fde_enc": 0, "lsda_enc": DW_EH_PE_omit}
            if aug.startswith("z"):
                _, p = _uleb(b, p)
                for ch in aug[1:]:
                    if ch == "R":
                        info["fde_enc"] = b[p]; p += 1
                    elif ch == "L":
                        info["lsda_enc"] = b[p]; p += 1
                    elif ch == "P":
                        penc = b[p]; p += 1
                        _, p = _enc(b, p, penc, base + p)
            cies[i] = info
        else:
            cie = cies.get(rec - cid)
            if cie:
                p = rec + 4
                start, p = _enc(b, p, cie["fde_enc"], base + p)
                _, p = _enc(b, p, cie["fde_enc"] & 0x0F, base + p)
                if cie["aug"].startswith("z"):
                    _, p = _uleb(b, p)
                    if "L" in cie["aug"]:
                        lsda, p = _enc(b, p, cie["lsda_enc"], base + p)
                        if lsda:
                            out[start & ~1] = lsda
        i = nxt
    return out


def parse_lsda(read, lsda, func_start):
    """Landing pads (absolute, bit 0 clear) named by one LSDA's call-site table."""
    b = read(lsda, 4096)
    i = 0
    lp_enc = b[i]; i += 1
    lpstart, i = _enc(b, i, lp_enc, lsda + i)
    if lpstart is None:
        lpstart = func_start
    tt_enc = b[i]; i += 1
    if tt_enc != DW_EH_PE_omit:
        _, i = _uleb(b, i)
    cs_enc = b[i]; i += 1
    cs_len, i = _uleb(b, i)
    end = i + cs_len
    if end > len(b):
        b = read(lsda, end + 16)
    pads = set()
    while i < end:
        _, i = _enc(b, i, cs_enc & 0x0F, 0)   # start (offset from function start)
        _, i = _enc(b, i, cs_enc & 0x0F, 0)   # length
        lp, i = _enc(b, i, cs_enc & 0x0F, 0)  # landing pad (offset from lpstart)
        _, i = _uleb(b, i)                    # action
        if lp:
            pads.add((lpstart + lp) & ~1)
    return sorted(pads)


def landing_pads(image):
    out = {}
    for f, l in lsda_index(image):
        pads = parse_lsda(image.read, l, f)
        if pads:
            out[f] = pads
    return out


# Trap written over a landing pad that has no room for a stub: an undefined
# instruction the kernel recognises by address (trap table: original -> NT).
THUMB_TRAP = struct.pack("<H", 0xDE4E)          # udf #0x4e
ARM_TRAP = struct.pack("<I", 0xE7F4E4FE)        # udf #0x4e4e


def stub_len(addr, arm):
    return 8 if arm else (12 if addr % 4 == 0 else 14)


def place_pads(start, end, arm, pads, start_stub=True):
    """Decide, for one translated function, what goes over each landing pad.
    The start stub owns [start, start+stub); each pad gets a full entry stub when it
    fits before the next pad and the function end, else a trap (2 bytes Thumb, 4
    ARM), else nothing ('conflict': the pad lies inside an earlier stub).
    Returns {pad: 'stub' | 'trap' | 'conflict'}."""
    free = start + (stub_len(start, arm) if start_stub else 0)
    out = {}
    pads = sorted(p for p in pads if start <= p < end)
    for k, p in enumerate(pads):
        limit = min(pads[k + 1] if k + 1 < len(pads) else end, end)
        if p < free:
            out[p] = "conflict"
            continue
        n = stub_len(p, arm)
        if p + n <= limit:
            out[p] = "stub"
            free = p + n
            continue
        t = len(ARM_TRAP if arm else THUMB_TRAP)
        if p + t <= limit:
            out[p] = "trap"
            free = p + t
        else:
            out[p] = "conflict"
    return out
