#!/usr/bin/env python3
"""Dump launchd jobs from the __xpcd_cache section of a legacy armv7 dyld cache.

launchd 2.0 in the watchOS 1.0 factory image (12S12130e) imports its job database
from this section instead of /System/Library/LaunchDaemons.

Usage: python3 -I xpcd_jobs.py <image-root> [--jobs] [--grep SUBSTRING]
  (default: one line per RunAtLoad job; --jobs: every job; --grep: jobs whose
   label, program or services contain SUBSTRING)
"""
import mmap
import plistlib
import struct
import sys
from pathlib import Path

args = sys.argv[1:]
root = Path(args[0])
show_all = "--jobs" in args
needle = ""
if "--grep" in args:
    needle = args[args.index("--grep") + 1].lower()

cache = root / "System/Library/Caches/com.apple.dyld/dyld_shared_cache_armv7"
with cache.open("rb") as handle, mmap.mmap(handle.fileno(), 0, access=mmap.ACCESS_READ) as data:
    mapping_offset, mapping_count, image_offset, image_count = struct.unpack_from("<4I", data, 16)
    maps = [struct.unpack_from("<QQQII", data, mapping_offset + 32 * i) for i in range(mapping_count)]

    def offset(address):
        return next(off + address - start for start, size, off, *_ in maps if start <= address < start + size)

    target = b"/System/Library/Caches/com.apple.xpcd/xpcd_cache.dylib"
    header = None
    for i in range(image_count):
        address, _, _, path_offset, _ = struct.unpack_from("<QQQII", data, image_offset + 32 * i)
        if data[path_offset:data.find(b"\0", path_offset)] == target:
            header = address
            break
    if header is None:
        raise SystemExit("xpcd_cache.dylib absent")

    base = offset(header)
    commands = struct.unpack_from("<I", data, base + 16)[0]
    command_offset = base + 28
    sections = []
    for _ in range(commands):
        command, length = struct.unpack_from("<II", data, command_offset)
        if command == 1:
            count = struct.unpack_from("<I", data, command_offset + 48)[0]
            sections.extend(command_offset + 56 + 68 * j for j in range(count))
        command_offset += length
    section, = [entry for entry in sections if data[entry:entry + 16].rstrip(b"\0") == b"__xpcd_cache"]
    address, capacity = struct.unpack_from("<II", data, section + 32)
    contents = plistlib.loads(data[offset(address):offset(address) + capacity])

jobs = contents["LaunchDaemons"]
for path, job in sorted(jobs.items()):
    label = job.get("Label", path)
    prog = job.get("Program") or " ".join(job.get("ProgramArguments") or [])
    services = list((job.get("MachServices") or {}).keys())
    if needle:
        hay = " ".join([label, path, prog] + services).lower()
        if needle not in hay:
            continue
    elif not show_all and not job.get("RunAtLoad"):
        continue
    flags = "".join(c for c, k in (("R", "RunAtLoad"), ("K", "KeepAlive"), ("D", "Disabled")) if job.get(k))
    print(f"{flags:3} {label:45} {prog}")
    if show_all or needle:
        for s in services:
            print(f"       mach: {s}")
        for k in ("LimitLoadFromHardware", "LimitLoadToHardware", "UserName", "POSIXSpawnType", "LaunchOnlyOnce"):
            if k in job:
                print(f"       {k}: {job[k]}")
