#!/usr/bin/env python3
"""Prune the armv7k job cache in a mounted Daytona 14S281a image."""
import argparse
import plistlib
import struct
from pathlib import Path

CACHE_PATH = "System/Library/Caches/com.apple.xpcd/xpcd_cache.dylib"
UI_JOBS = {
    "com.apple.backboardd",
    "com.apple.Carousel",
    "com.apple.cfprefsd.xpc.daemon",
    "com.apple.configd",
    "com.apple.mediaserverd",
    "com.apple.mobile.keybagd",
    "com.apple.mobilegestalt.xpc",
    "com.apple.notifyd",
    "com.apple.powerd",
    "com.apple.syslogd",
}


def cache_section(data):
    magic, count = struct.unpack_from(">2I", data)
    if magic != 0xCAFEBABE:
        raise ValueError("expected the Daytona fat xpcd cache")
    slices = [struct.unpack_from(">5I", data, 8 + 20 * i) for i in range(count)]
    _, _, start, size, _ = next(item for item in slices if item[:2] == (12, 12))
    if struct.unpack_from("<I", data, start)[0] != 0xFEEDFACE:
        raise ValueError("expected a 32-bit little-endian armv7k Mach-O")

    command = start + 28
    command_count = struct.unpack_from("<I", data, start + 16)[0]
    for _ in range(command_count):
        kind, length = struct.unpack_from("<2I", data, command)
        if kind == 1:  # LC_SEGMENT
            section_count = struct.unpack_from("<I", data, command + 48)[0]
            for i in range(section_count):
                section = command + 56 + i * 68
                if data[section:section + 16].rstrip(b"\0") != b"__xpcd_cache":
                    continue
                capacity, offset = struct.unpack_from("<2I", data, section + 36)
                if offset + capacity > size:
                    raise ValueError("job cache section extends beyond its Mach-O slice")
                return section + 36, start + offset, capacity
        command += length
    raise ValueError("missing __xpcd_cache section")


def job_label(path, job):
    return job.get("Label", Path(path).stem)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path, help="mount point of the image copy")
    parser.add_argument("--check", action="store_true", help="list cached jobs")
    parser.add_argument("--keep", action="append", default=[], help="additional job label")
    parser.add_argument("--drop", action="append", default=[], help="omit a default job")
    parser.add_argument("--on-demand", action="append", default=[],
                        help="keep the job registered and remove its eager start flags")
    args = parser.parse_args()

    path = args.root / CACHE_PATH
    data = bytearray(path.read_bytes())
    section_size, offset, capacity = cache_section(data)
    cache = plistlib.loads(data[offset:offset + capacity])
    jobs = cache["LaunchDaemons"]
    if not args.check:
        keep = UI_JOBS.union(args.keep).difference(args.drop)
        retained = {name: job for name, job in jobs.items() if job_label(name, job) in keep}
        missing = keep.difference(job_label(name, job) for name, job in retained.items())
        if missing:
            raise SystemExit(f"Missing jobs: {', '.join(sorted(missing))}")
        on_demand = set(args.on_demand)
        missing = on_demand.difference(keep)
        if missing:
            raise SystemExit(f"On-demand jobs must be retained: {', '.join(sorted(missing))}")
        for name, job in retained.items():
            if job_label(name, job) in on_demand:
                job.pop("RunAtLoad", None)
                job.pop("KeepAlive", None)
        cache["LaunchDaemons"] = retained
        blob = plistlib.dumps(cache, fmt=plistlib.FMT_BINARY)
        if len(blob) > capacity:
            raise SystemExit(f"Replacement is {len(blob)} bytes, capacity is {capacity}")
        data[offset:offset + capacity] = blob.ljust(capacity, b"\0")
        struct.pack_into("<I", data, section_size, len(blob))
        path.write_bytes(data)
        print(f"Kept {len(retained)} of {len(jobs)} launchd jobs")
        jobs = retained
    for label in sorted(job_label(name, job) for name, job in jobs.items()):
        print(label)


if __name__ == "__main__":
    main()
