#!/usr/bin/env python3
"""ntc: NanoTranslate compiler driver (prototype).

Translates armv7k Thumb-2 functions from a dyld shared cache (or a standalone
Mach-O) into an ARMv6KZ ARM-mode blob, plus the entry stubs to write over the
original function entries.

  ntc.py --cache CACHE --roots _adler32,_crc32 --image /usr/lib/libz.1.dylib \
         --base 0x3f000000 --out build/libz

Closure: starting from the roots, every direct BL/B target and every target
reached through an ARM __picsymbolstub4 (followed through its lazy pointer, which
the cache holds pre-bound) is added, across images. Functions made only of ARMv6
Thumb-1 encodings stay in place and run natively.

Outputs  OUT.s  OUT.o  OUT.elf  OUT.bin  OUT.json (manifest: functions, stubs).
"""
import argparse, hashlib, json, os, struct, subprocess, sys, bisect
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
from nt.macho import DyldCache, MachOFile
from nt import xlate, lsda, ntformat
from nt.replacements import REPLACEMENTS as replacements, replacement_sources

AS = ["arm-none-eabi-as", "-march=armv6kz", "-mfpu=vfpv2", "-mfloat-abi=hard"]
LD = "arm-none-eabi-ld"


def macho_symbols(path):
    """Symbols of a standalone armv7k Mach-O (local ones too), via nm."""
    out = subprocess.run(["nm", "-arch", "armv7k", path], capture_output=True, text=True).stdout
    syms = {}
    for line in out.splitlines():
        p = line.split()
        if len(p) == 3 and p[1] in "tT":
            syms.setdefault(int(p[0], 16) & ~1, p[2])
    return syms


class Program:
    """Function index over a cache (all images) or one Mach-O."""

    def __init__(self, cache=None, macho=None):
        self.cache, self.macho = cache, macho
        self.read = cache.read if cache else macho.read
        self._imgs = {}
        if cache:
            self.ranges = []  # (text_start, text_end, image_path)
            seen = set()
            for a, p in cache.image_list:
                if a in seen:
                    continue
                seen.add(a)
                im = cache.image(p)
                t = im.section("__TEXT", "__text")
                if t:
                    self.ranges.append((t.addr, t.addr + t.size, p))
            self.ranges.sort()
            self.starts_ = [r[0] for r in self.ranges]
        else:
            t = macho.image.section("__TEXT", "__text")
            self.ranges = [(t.addr, t.addr + t.size, macho.image.path)]
            self.starts_ = [t.addr]
            self._imgs[macho.image.path] = self._info(macho.image)

    def _info(self, im):
        t = im.section("__TEXT", "__text")
        fs = [a for a in im.function_starts() if t.addr <= a < t.addr + t.size]
        syms = self.cache.symbols(im) if self.cache else macho_symbols(self.macho.path)
        return {"image": im, "fs": fs, "arm": im.arm_mode_starts(), "end": t.addr + t.size, "dic": im.data_in_code(), "syms": syms,
                "stubs": im.section("__TEXT", "__picsymbolstub4") or im.section("__TEXT", "__symbolstub1"),
                "pads": lsda.landing_pads(im)}

    def info_for(self, addr):
        k = bisect.bisect_right(self.starts_, addr) - 1
        if k < 0 or not (self.ranges[k][0] <= addr < self.ranges[k][1]):
            return None
        p = self.ranges[k][2]
        if p not in self._imgs:
            self._imgs[p] = self._info(self.cache.image(p))
        return self._imgs[p]

    def containing(self, addr):
        """(start, end, info) of the function whose range holds addr."""
        inf = self.info_for(addr)
        if not inf or not inf["fs"]:
            return None
        fs = inf["fs"]
        k = bisect.bisect_right(fs, addr) - 1
        if k < 0:
            return None
        end = fs[k + 1] if k + 1 < len(fs) else inf["end"]
        return fs[k], end, inf

    def bounds(self, addr):
        inf = self.info_for(addr)
        if not inf:
            return None
        fs = inf["fs"]
        k = bisect.bisect_left(fs, addr)
        if k == len(fs) or fs[k] != addr:
            return None
        end = fs[k + 1] if k + 1 < len(fs) else inf["end"]
        return addr, end, inf

    def name(self, addr):
        inf = self.info_for(addr)
        return inf["syms"].get(addr) if inf else None

    def find_symbol(self, image_path, sym):
        im = self.cache.image(image_path) if self.cache else self.macho.image
        inf = self._imgs.get(im.path) or self._info(im)
        self._imgs[im.path] = inf
        for a, n in inf["syms"].items():
            if n == sym:
                return a
        if self.macho:   # aliases: nm lists several names for one address
            out = subprocess.run(["nm", "-arch", "armv7k", self.macho.path], capture_output=True, text=True).stdout
            for line in out.splitlines():
                p = line.split()
                if len(p) == 3 and p[2] == sym:
                    return int(p[0], 16) & ~1
        raise KeyError(sym)

    def resolve_stub(self, addr):
        """ARM __picsymbolstub4: ldr ip,[pc,#k]; add ip,pc,ip; ldr pc,[ip]; .word off."""
        w = struct.unpack("<4I", self.read(addr, 16))
        if w[0] & 0xFFFFF000 == 0xE59FC000 and w[1] == 0xE08FC00C and w[2] == 0xE59CF000:
            lazy = (addr + 12) + w[3]  # add ip, pc(=addr+4+8), ip ; literal holds lazy - (addr+12)
            tgt = struct.unpack("<I", self.read(lazy, 4))[0]
            return tgt, lazy
        return None, None


def build(prog, roots, base, out, max_funcs=5000, verbose=False):
    """Closure over direct references. Instruction set of a target comes from the
    reference (Thumb BL -> Thumb, BLX imm -> the other set, B -> same set); only roots
    fall back to LC_FUNCTION_STARTS' Thumb bit, which hand-written asm sometimes lacks.
    A reference into the middle of a function becomes an extra entry of that function."""
    plan = {}       # function start (or island / unknown) -> dict
    queue = []

    def ref(addr, arm):
        a = addr & ~1
        isl = xlate.island_target(prog.read, a)
        if isl is not None:
            if a not in plan:
                plan[a] = {"addr": a, "mode": "island", "target": isl}
                ref(isl, not isl & 1)
            return
        b = prog.containing(a)
        if not b:
            tgt, lazy = prog.resolve_stub(a)
            if tgt:  # ARM symbol stub (ARMv6-clean, runs as is): plan what it jumps to
                if a not in plan:
                    plan[a] = {"addr": a, "mode": "stub", "target": tgt, "lazy_ptr": lazy}
                    ref(tgt, not tgt & 1)
                return
            plan.setdefault(a, {"addr": a, "mode": "unknown-bounds"})
            return
        start, end, inf = b
        f = plan.get(start)
        if f is None:
            if len(plan) >= max_funcs:
                return
            f = plan[start] = {"addr": start, "end": end, "name": prog.name(start), "image": inf["image"].path,
                               "entries": [], "arm": None, "mode": "pending"}
        if a == start:
            f["start_ref"] = True
        if a == start and arm is None:
            arm = start in inf["arm"]
        if f["arm"] is None and arm is not None:
            f["arm"] = arm
        if a != start and a not in f["entries"]:
            f["entries"].append(a)
            queue.append(start)
        elif f["mode"] == "pending" and start not in queue:
            queue.append(start)

    for r in roots:
        ref(r, None)
    done_entries = {}
    while queue:
        start = queue.pop()
        p = plan[start]
        key = tuple(sorted(p["entries"]))
        if done_entries.get(start) == key and p["mode"] != "pending":
            continue
        done_entries[start] = key
        inf = prog.info_for(start)
        end = p["end"]
        arm = bool(p["arm"]) if p["arm"] is not None else start in inf["arm"]
        p["arm"] = arm
        code_hash = hashlib.sha1(prog.read(start, end - start)).hexdigest()
        p["sha1"] = code_hash
        rep = replacements.get(code_hash)
        if rep:
            p.update(mode="replace", replacement=rep)
            continue
        try:
            insns, _ = xlate.decode_function(prog.read, start, end, inf["dic"], arm, p["entries"],
                                             p.get("start_ref", False))
        except xlate.Unsupported as e:
            p.update(mode="unsupported", why=str(e))
            continue
        native = xlate.arm_native_ok(insns) if arm else xlate.thumb1_native_ok(insns)
        p["mode"] = "native" if native else "xlate"
        pads = inf["pads"].get(start, []) if not native else []
        if pads:   # C++ landing pads: only the unwinder reaches them (WO-09)
            p["pads"] = pads
            if any(lp not in p["entries"] for lp in pads):
                for lp in pads:
                    ref(lp, arm)
                continue          # ref() queued the function again with the pads as entries
        for i in insns:
            if i.addr + i.size >= end and not xlate._uncond(i):
                ref(i.addr + i.size, arm)   # runs off the end into the next function
            if i.op in ("bl", "b", "blx") and i.ops and i.ops[0].type == xlate.A.ARM_OP_IMM:
                t = i.ops[0].imm
                if start <= t < end:
                    continue
                other = (i.op == "blx")
                tarm = (not arm) if other else arm
                if other or arm:
                    tgt, _ = prog.resolve_stub(t)
                    if tgt:
                        ref(tgt, not tgt & 1)
                        continue
                ref(t, tarm)
    return emit_all(prog, plan, base, out)


def emit_all(prog, plan, base, out):
    """Translate every planned function. A function that fails is demoted to
    'unsupported' and the whole unit is re-emitted, so no caller refers to it by
    label (they go through its original address instead)."""
    while True:
        known = {a for a, p in plan.items() if p["mode"] in ("xlate", "replace")}
        mids = {e for a, p in plan.items() if p["mode"] == "xlate" for e in p.get("entries", [])}
        islands = {a: p["target"] & ~1 for a, p in plan.items() if p["mode"] == "island"}
        known |= mids

        def label_of(a):
            if a in mids:
                return f"L{a:x}"
            p = plan.get(a)
            if p and p["mode"] == "replace":
                return p["replacement"]
            return f"F_{a:x}"

        parts = [".syntax unified", ".arm", ".text", xlate.RUNTIME_S]
        failed = False
        for a in sorted(known):
            if a in mids or a not in plan:
                continue
            p = plan[a]
            if p["mode"] in ("island", "replace"):
                continue
            inf = prog.info_for(a)
            try:
                fx = xlate.FunctionXlator(prog.read, a, p["end"], inf["dic"], inf["image"], known, label_of,
                                          arm=p.get("arm", False), entries=p.get("entries", []),
                                          redirect={i: plan[i]["target"] for i in islands},
                                          start_is_entry=p.get("start_ref", False))
                body = fx.translate(label_of(a))
            except xlate.Unsupported as e:
                p["mode"] = "unsupported"
                p["why"] = str(e)
                failed = True
                continue
            parts.append(f"@ ---- {p.get('name') or hex(a)} [{a:#x},{p['end']:#x}) {p['image']}")
            parts.append(body)
            p["notes"] = fx.notes
        if not failed:
            return assemble(prog, plan, parts, base, out)


def assemble(prog, plan, parts, base, out):
    os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
    open(out + ".s", "w").write("\n".join(parts) + "\n")
    r = subprocess.run(AS + [out + ".s", "-o", out + ".o"], capture_output=True, text=True)
    if r.returncode:
        sys.stderr.write(r.stderr[:6000])
        raise SystemExit("assembler rejected the translation (see above)")
    objs = [out + ".o"] + replacement_objects(plan, out)
    # NT_SLIDE=0 marks literals that hold original-image addresses; --emit-relocs keeps
    # their R_ARM_ABS32 in the output so they become slide relocations (WO-08)
    subprocess.run([LD, "-Ttext", hex(base), "-e", "0", "--defsym", f"{xlate.SLIDE_SYM}=0", "--emit-relocs",
                    "-o", out + ".elf"] + objs, check=True)
    subprocess.run(["arm-none-eabi-objcopy", "-O", "binary", out + ".elf", out + ".bin"], check=True)
    syms = {}
    for line in subprocess.run(["arm-none-eabi-nm", out + ".elf"], capture_output=True, text=True).stdout.splitlines():
        v, t, n = line.split()
        syms[n] = int(v, 16)
    stubs, traps = [], []
    for a, p in sorted(plan.items()):
        if p["mode"] not in ("xlate", "replace"):
            continue
        p["xaddr"] = syms[f"F_{a:x}" if p["mode"] == "xlate" else p["replacement"]]
        mk = (lambda e, t: xlate.arm_entry_stub(t)) if p.get("arm") else xlate.entry_stub
        if p["mode"] == "replace" or p.get("start_ref", True):
            st = mk(a, p["xaddr"])
            if p["end"] - a < len(st):
                p["stub_conflict"] = f"function is {p['end'] - a} bytes, stub {len(st)}"
            stubs.append({"addr": a, "bytes": st.hex()})
            if p["mode"] == "xlate" and p.get("pads"):
                for lp, how in sorted(lsda.place_pads(a, p["end"], p.get("arm"), p["pads"]).items()):
                    t = syms[f"L{lp:x}"]
                    if how == "stub":
                        stubs.append({"addr": lp, "bytes": mk(lp, t).hex(), "pad": True})
                    elif how == "trap":
                        traps.append({"addr": lp, "target": t,
                                      "bytes": (lsda.ARM_TRAP if p.get("arm") else lsda.THUMB_TRAP).hex()})
                    else:
                        p.setdefault("pad_conflict", []).append(f"{lp:#x}")
        else:
            # the start is data (a constant table): stub each referenced code entry
            # instead, never overwriting the table or an earlier entry's stub
            free = a
            for e in sorted(p["entries"]):
                st = mk(e, syms[f"L{e:x}"])
                if e < free or e + len(st) > p["end"]:
                    p.setdefault("stub_conflict", []).append(f"{e:#x}")
                    continue
                stubs.append({"addr": e, "bytes": st.hex()})
                free = e + len(st)
    relocs = slide_relocs(out + ".elf", base)
    man = {"base": base, "size": os.path.getsize(out + ".bin"), "blob": os.path.abspath(out + ".bin"),
           "slide_relocs": relocs,
           "functions": [plan[a] for a in sorted(plan)], "stubs": stubs, "traps": traps,
           "reverse": reverse_table(syms, plan),
           "runtime": {k: v for k, v in syms.items() if k.startswith("__nt_")}}
    man["ntfile"] = os.path.abspath(out + ".nt")
    uuid = bytes(prog.cache.mm[0x58:0x68]) if prog.cache else bytes(16)
    ntformat.write(man, out + ".nt", uuid)
    json.dump(man, open(out + ".json", "w"), indent=1, default=str)
    modes = {}
    for p in plan.values():
        modes[p["mode"]] = modes.get(p["mode"], 0) + 1
    print(f"{out}: {modes}, blob {man['size']} bytes at {base:#x}")
    for p in plan.values():
        if p["mode"] == "unsupported":
            print(f"  unsupported {p.get('name') or hex(p['addr'])}: {p.get('why')}")
    return man


def reverse_table(syms, plan):
    """NT -> original address table (WO-09), sorted by NT address: [nt, orig, kind].
    kind 0: the translated code of the original instruction at orig (from the
    L<orig> labels; when several labels share an NT address, the last one is the
    instruction whose code starts there -- the others emitted no code, e.g. IT);
    kind 1: inside a replacement for the function at orig (its CFI does not apply);
    kind 2: runtime helper / no original instruction (orig 0).
    A PC maps to the last row at or below it."""
    rows = {}
    reps = {p["replacement"]: a for a, p in plan.items() if p["mode"] == "replace"}
    for n, v in syms.items():
        if n.startswith("L") and not n.startswith("Lnt"):
            try:
                o = int(n[1:], 16)
            except ValueError:
                continue
            k = (v, 0)
            if k not in rows or rows[k] < o:
                rows[k] = o
        elif n in reps:
            rows[(v, 1)] = reps[n]
        elif n.startswith("__nt_"):
            rows[(v, 2)] = 0
    out, seen = [], {}
    for (v, kind), o in sorted(rows.items()):
        if v in seen:          # an instruction label beats a helper/replacement name
            if kind == 0:
                out[seen[v]] = [v, o, 0]
            continue
        seen[v] = len(out)
        out.append([v, o, kind])
    return out


def slide_relocs(elf, base):
    """Blob offsets of the 32-bit words that hold original-image addresses: every
    R_ARM_ABS32 against SLIDE_SYM that the linker kept (--emit-relocs)."""
    out = []
    txt = subprocess.run(["arm-none-eabi-readelf", "-rW", elf], capture_output=True, text=True).stdout
    for line in txt.splitlines():
        p = line.split()
        if len(p) >= 5 and p[2] == "R_ARM_ABS32" and p[4] == xlate.SLIDE_SYM:
            out.append(int(p[0], 16) - base)
        elif len(p) >= 5 and p[4] == xlate.SLIDE_SYM:
            raise SystemExit(f"unexpected relocation against {xlate.SLIDE_SYM}: {line}")
    return sorted(out)


def replacement_objects(plan, out):
    """Compile the ARMv6 replacement sources the plan uses (GCC, -march=armv6kz -marm)."""
    objs = []
    srcs = set()
    for p in plan.values():
        if p["mode"] == "replace":
            s = replacement_sources[p["replacement"]]
            srcs.update(s if isinstance(s, tuple) else (s,))
    for src in sorted(srcs):
        o = out + "." + os.path.basename(src) + ".o"
        subprocess.run(["arm-none-eabi-gcc", "-c", "-O2", "-march=armv6kz", "-marm", "-mfpu=vfpv2",
                        "-mfloat-abi=hard", "-ffreestanding", "-fno-builtin", "-fno-tree-loop-distribute-patterns", "-o", o, src], check=True)
        objs.append(o)
    return objs


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cache")
    ap.add_argument("--macho")
    ap.add_argument("--image", help="image for --roots symbol lookup")
    ap.add_argument("--roots", required=True, help="comma list of symbols or 0x addresses")
    ap.add_argument("--base", default="0x3f000000")
    ap.add_argument("--out", required=True)
    ap.add_argument("--max", type=int, default=5000)
    a = ap.parse_args()
    prog = Program(cache=DyldCache(a.cache)) if a.cache else Program(macho=MachOFile(a.macho))
    roots = []
    for r in a.roots.split(","):
        roots.append(int(r, 16) if r.startswith("0x") else prog.find_symbol(a.image, r))
    build(prog, roots, int(a.base, 16), a.out, a.max)


if __name__ == "__main__":
    main()
