#!/usr/bin/env python3
"""Configure the standalone launchd plists in a mounted 13S661 image copy."""

import argparse
import plistlib
from pathlib import Path

REQUIRED = {
    "com.apple.Carousel",
    "com.apple.assertiond",
    "com.apple.backboardd",
    "com.apple.cfprefsd.xpc.daemon",
    "com.apple.lsd",
    "com.apple.mediaserverd",
    "com.apple.mobile.keybagd",
    "com.apple.notifyd",
    "com.apple.powerd",
}
ON_DEMAND = {"com.apple.mediaserverd", "com.apple.powerd"}
JOB_DIRECTORIES = ("LaunchDaemons", "NanoLaunchDaemons")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("--keep", action="append", default=[])
    args = parser.parse_args()
    keep = REQUIRED | set(args.keep)
    library = args.root / "System/Library"
    with (library / "CoreServices/SystemVersion.plist").open("rb") as stream:
        if plistlib.load(stream)["ProductBuildVersion"] != "13S661":
            parser.error("expected watchOS 2.1 build 13S661")

    jobs = []
    for directory in JOB_DIRECTORIES:
        for path in sorted((library / directory).glob("*.plist")):
            with path.open("rb") as stream:
                job = plistlib.load(stream)
            if "Label" in job:
                jobs.append((path, job))
    missing = keep - {job["Label"] for _, job in jobs}
    if missing:
        parser.error(f"requested jobs absent: {', '.join(sorted(missing))}")

    archive = library / "N31InactiveJobs"
    disabled = [(path, archive / path.parent.name / path.name)
                for path, job in jobs if job["Label"] not in keep]
    for _, path in disabled:
        if path.exists():
            parser.error(f"archive entry already exists: {path}")
    for path, job in jobs:
        if job["Label"] not in keep:
            continue
        job.pop("Disabled", None)
        if job["Label"] in ON_DEMAND:
            job.pop("KeepAlive", None)
            job.pop("RunAtLoad", None)
        path.write_bytes(plistlib.dumps(job))
    for source, destination in disabled:
        destination.parent.mkdir(parents=True, exist_ok=True)
        source.rename(destination)
    print(f"Kept {len(jobs) - len(disabled)} launchd plists, moved {len(disabled)} aside")


if __name__ == "__main__":
    main()
