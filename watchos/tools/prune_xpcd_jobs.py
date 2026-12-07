#!/usr/bin/env python3
"""Rewrite the 12S12130e shared-cache job set to a chosen subset.

launchd 2.0 in this image imports its jobs from __xpcd_cache inside the dyld
shared cache, so trimming /System/Library/LaunchDaemons on disk changes nothing.
This rewrites the cache copy and keeps the plist inside its section capacity.

    python3 prune-xpcd-jobs.py MOUNT_ROOT KEEP [KEEP ...]

KEEP entries are plist basenames such as com.apple.SwitchBoard.plist.  A KEEP
entry of "*" keeps everything (useful to only normalize SwitchBoard's limits).
"""
import mmap
import plistlib
import struct
import sys
from pathlib import Path

root = Path(sys.argv[1])
keep = set(sys.argv[2:])
if not keep:
    raise SystemExit(__doc__)

job_path = root / "System/Library/LaunchDaemons/com.apple.SwitchBoard.plist"
switchboard = plistlib.loads(job_path.read_bytes())

cache_path = root / "System/Library/Caches/com.apple.dyld/dyld_shared_cache_armv7"
with cache_path.open("r+b") as handle, mmap.mmap(handle.fileno(), 0) as data:
    mapping_offset, mapping_count, image_offset, image_count = struct.unpack_from("<4I", data, 16)
    maps = [struct.unpack_from("<QQQII", data, mapping_offset + 32 * index) for index in range(mapping_count)]

    def offset(address):
        return next(off + address - start for start, size, off, *_ in maps if start <= address < start + size)

    target = b"/System/Library/Caches/com.apple.xpcd/xpcd_cache.dylib"
    header = None
    for index in range(image_count):
        address, _, _, path_offset, _ = struct.unpack_from("<QQQIII", data, image_offset + 32 * index)[:5]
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
    start = offset(address)
    contents = plistlib.loads(data[start:start + capacity])

    jobs = contents["LaunchDaemons"]
    before = len(jobs)
    if "*" not in keep:
        kept = {}
        for path, job in jobs.items():
            if Path(path).name in keep:
                kept[path] = job
        missing = keep - {Path(path).name for path in jobs}
        if missing:
            print("wanted but absent:", sorted(missing))
        jobs = kept
    # Normalize SwitchBoard so the model gate cannot hide it.
    for path, job in list(jobs.items()):
        if Path(path).name == "com.apple.SwitchBoard.plist":
            normalized = {k: v for k, v in job.items() if k != "LimitLoadFromHardware"}
            normalized["RunAtLoad"] = True
            jobs[path] = normalized
            print("SwitchBoard job:", sorted(normalized.keys()))
    contents["LaunchDaemons"] = jobs

    replacement = plistlib.dumps(contents, fmt=plistlib.FMT_BINARY)
    if len(replacement) > capacity:
        raise SystemExit(f"updated plist {len(replacement)} exceeds section capacity {capacity}")
    data[start:start + capacity] = replacement.ljust(capacity, b"\0")
    struct.pack_into("<I", data, section + 36, len(replacement))
    data.flush()
    print(f"jobs {before} -> {len(jobs)}; section {capacity:#x} -> {len(replacement):#x}")
