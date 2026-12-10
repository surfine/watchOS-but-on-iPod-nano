#!/usr/bin/env python3
"""Lock the bootargs cmdline inside an XBOT kernel bundle.

The NanoApps loader app (Apps/iOS.nanoapp/app.hbapp) rewrites the bootargs
region of /iOS/xnu_ios.bin before it jumps to the kernel:

    patch_xbot_bundle(): if (regs[i].dst_pa == xh->bootargs_pa &&
                              regs[i].src_off + 312 <= bsize &&
                              regs[i].copy_len >= 312)
        -> zero 256 bytes and write its own cmdline
            "rd=disk0 serial=3 debug=0x144 ios4=N ios_ver=N fips_mode=0
             n31_native=1 [n31_primary_565=1] n31_nand_rw=N [logo flag]"

That cmdline is missing the keys our watchOS kernels actually parse
(n31_armv7k, n31_cpusubtype, n31_shim_sctl, n31_wq_p80, n31_board, n31_noui,
n31_debug, n31_ctl ...), so the loader would boot a different kernel
configuration than the one that was tested in NanoEmu.

This tool appends one extra region to the bundle:

    dst_pa = bootargs_pa + 56   (the cmdline field inside struct boot_args)
    src_off = <a pristine copy of the embedded cmdline, appended at EOF>
    copy_len = 256, zero_len = 0

The loader cannot match that region (its dst_pa is not xh->bootargs_pa), and
because it is copied *after* the boot_args region, the stub overwrites the
loader's cmdline with ours again.  Everything else in the bundle - the kernel
segments byte for byte - is untouched.

--set KEY=VALUE (repeatable)
    Add or replace keys in the locked cmdline.  The same bytes are written to
    the embedded bootargs copy and to the restore region, so the kernel sees
    them no matter which copy the loader ends up using.  Nothing else in the
    bundle changes, and no kernel rebuild is involved - only the cmdline.

Usage: lock_bundle_cmdline.py <in.bin> <out.bin> [--set KEY=VALUE ...]
"""
import struct
import sys

STUB_AREA = 0x400
HDR_MAGIC = 0x544F4258
BOOT_ARGS_CMDLINE_OFF = 56      # cmdline[] inside struct boot_args
BOOT_ARGS_CMDLINE_LEN = 256
BOOT_ARGS_STRUCT_LEN = 312      # 2H4I6I3I + 256s


def align_up(v, a):
    return (v + a - 1) & ~(a - 1)


def parse_args(argv):
    """Split argv into (positional, --set KEY=VALUE pairs).

    Everything that is not an option is positional, so the caller can still
    write "lock_bundle_cmdline.py in.bin out.bin --set k=v".
    """
    sets = []
    pos = []
    i = 0
    while i < len(argv):
        a = argv[i]
        if a == "--set":
            if i + 1 >= len(argv):
                sys.exit("--set needs KEY=VALUE")
            sets.append(argv[i + 1])
            i += 2
        elif a.startswith("--set="):
            sets.append(a[len("--set="):])
            i += 1
        elif a.startswith("-") and a != "-":
            sys.exit("unknown option: %s" % a)
        else:
            pos.append(a)
            i += 1
    for s in sets:
        if "=" not in s:
            sys.exit("--set expects KEY=VALUE, got %r" % s)
    return pos, sets


def apply_sets(cmdline, sets):
    """Add or replace 'key=value' pairs in a cmdline string."""
    parts = cmdline.split()
    out = []
    for p in parts:
        out.append(p)
    for s in sets:
        key = s.split("=", 1)[0]
        out = [p for p in out if p.split("=", 1)[0] != key]
        out.append(s)
    return " ".join(out)


def main():
    argv = sys.argv[1:]
    pos, sets = parse_args(argv)
    if len(pos) < 2:
        sys.exit("usage: lock_bundle_cmdline.py <in.bin> <out.bin> [--set KEY=VALUE ...]")
    src, dst = pos[0], pos[1]

    with open(src, "rb") as f:
        data = bytearray(f.read())

    magic, entry_pa, bootargs_pa, top_pa, n = struct.unpack_from("<5I", data, STUB_AREA)
    if magic != HDR_MAGIC:
        sys.exit("not an XBOT bundle (magic 0x%08x)" % magic)
    table = []
    for i in range(n):
        table.append(struct.unpack_from("<4I", data, STUB_AREA + 20 + 16 * i))

    cmd_region = None
    restore_region = None
    for i, (dst_pa, src_off, copy_len, zero_len) in enumerate(table):
        if dst_pa == bootargs_pa + BOOT_ARGS_CMDLINE_OFF and copy_len == BOOT_ARGS_CMDLINE_LEN:
            restore_region = i
        if dst_pa == bootargs_pa and cmd_region is None:
            cmd_region = i
    if cmd_region is None:
        sys.exit("no bootargs region (dst_pa=0x%08x) in bundle" % bootargs_pa)

    _, bootargs_src, copy_len, _ = table[cmd_region]
    if copy_len < BOOT_ARGS_STRUCT_LEN:
        sys.exit("bootargs region copy_len=0x%x is too small" % copy_len)

    pristine_off = bootargs_src + BOOT_ARGS_CMDLINE_OFF
    pristine = bytes(data[pristine_off:pristine_off + BOOT_ARGS_CMDLINE_LEN])
    if pristine[0:1] == b"\x00":
        sys.exit("embedded cmdline is empty")
    cmdline = pristine.split(b"\x00", 1)[0].decode("ascii", "replace")

    if sets:
        cmdline = apply_sets(cmdline, sets)
        raw = cmdline.encode("ascii", "replace")
        if len(raw) >= BOOT_ARGS_CMDLINE_LEN:
            sys.exit("cmdline too long after --set: %d >= %d" % (len(raw), BOOT_ARGS_CMDLINE_LEN))
        padded = raw + b"\x00" * (BOOT_ARGS_CMDLINE_LEN - len(raw))
        # the kernel's own bootargs copy
        data[pristine_off:pristine_off + BOOT_ARGS_CMDLINE_LEN] = padded
        # and the restore region, if the bundle is already locked
        if restore_region is not None:
            r_dst, r_src, r_len, _ = table[restore_region]
            data[r_src:r_src + r_len] = padded[:r_len]

    if restore_region is not None:
        # already carries a restore region: keep the bundle byte-identical
        # except for the cmdline bytes we just patched.
        with open(dst, "wb") as f:
            f.write(data)
        print("%s already carries a cmdline restore region - patched in place" % src)
        print("  cmdline now: %s" % cmdline)
        if sets:
            print("  patched bytes: bootargs copy + restore region")
        return

    out = bytearray(data)

    # New table has one more entry -> the payload area moves by 16 bytes.
    old_payload = align_up(STUB_AREA + 20 + 16 * n, 16)
    new_payload = align_up(STUB_AREA + 20 + 16 * (n + 1), 16)
    # rebuild from the original data: keep the header+table area, open a gap
    # for the extra table entry, then re-append the original payload.
    out = bytearray(data[:old_payload])
    out += b"\x00" * (new_payload - old_payload)
    out += data[old_payload:]

    new_table = [(d, o + 16, c, z) for (d, o, c, z) in table]
    cmdline_off = len(out)
    raw = cmdline.encode("ascii", "replace")
    out += raw + b"\x00" * (BOOT_ARGS_CMDLINE_LEN - len(raw))
    new_table.append((bootargs_pa + BOOT_ARGS_CMDLINE_OFF, cmdline_off,
                      BOOT_ARGS_CMDLINE_LEN, 0))

    hdr = struct.pack("<5I", HDR_MAGIC, entry_pa, bootargs_pa, top_pa, n + 1)
    for e in new_table:
        hdr += struct.pack("<4I", *e)
    out[STUB_AREA:STUB_AREA + len(hdr)] = hdr

    with open(dst, "wb") as f:
        f.write(out)

    print("locked %s -> %s" % (src, dst))
    print("  regions %d -> %d, bundle %d -> %d bytes"
          % (n, n + 1, len(data), len(out)))
    print("  cmdline kept: %s" % cmdline)
    print("  restore region: dst=0x%08x src=0x%08x copy=%d"
          % (bootargs_pa + BOOT_ARGS_CMDLINE_OFF, cmdline_off, BOOT_ARGS_CMDLINE_LEN))


if __name__ == "__main__":
    main()
