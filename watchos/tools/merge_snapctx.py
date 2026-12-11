#!/usr/bin/env python3
"""Merge per-boot NanoTimeKit face-thumbnail caches (MEMORY-PLAN P4a).

Usage: merge_snapctx.py <outdir> <part> [<part> ...]
Each <part> is a tree exported by 18-nglr-run.sh (NGLR_SNAPOUT) holding
  private/var/mobile/Library/Caches/com.apple.Carousel.NanoTimeKit/SnapshotContexts.archive
  private/var/mobile/Library/Caches/com.apple.Carousel.sharedimagecache/ClockFaceSnapshots/*.cpbitmap
SnapshotContexts.archive is an NSKeyedArchiver plist whose root is an NSDictionary
key -> NTKFaceSnapshotContext.  The archives are merged by appending each part's objects
with renumbered UIDs and adding its keys to the root dictionary; only keys whose bitmap
exists in that part are kept, so a context never claims a thumbnail that is not there."""
import os, plistlib, shutil, sys

CTX = "private/var/mobile/Library/Caches/com.apple.Carousel.NanoTimeKit/SnapshotContexts.archive"
IMG = "private/var/mobile/Library/Caches/com.apple.Carousel.sharedimagecache/ClockFaceSnapshots"

def shift(v, off):
    if isinstance(v, plistlib.UID):
        return plistlib.UID(v.data + off) if v.data else v
    if isinstance(v, dict):
        return {k: shift(x, off) for k, x in v.items()}
    if isinstance(v, list):
        return [shift(x, off) for x in v]
    return v

def main():
    out, parts = sys.argv[1], sys.argv[2:]
    objs, keys, vals, base = None, [], [], None
    os.makedirs(os.path.join(out, IMG), exist_ok=True)
    for p in parts:
        cp = os.path.join(p, CTX)
        if not os.path.exists(cp):
            print("skip (no archive):", p); continue
        a = plistlib.load(open(cp, "rb"))
        o = a["$objects"]; root = o[a["$top"]["root"].data]
        if base is None:
            base = a; objs = [o[0]]
        off = len(objs) - 1
        objs.extend(shift(x, off) for x in o[1:])
        for kuid, vuid in zip(root["NS.keys"], root["NS.objects"]):
            key = o[kuid.data]
            bm = os.path.join(p, IMG, key + ".cpbitmap")
            if not os.path.exists(bm):
                print("  no bitmap for", key, "in", p); continue
            if any(objs[k.data] == key for k in keys):
                continue
            shutil.copy2(bm, os.path.join(out, IMG))
            keys.append(plistlib.UID(kuid.data + off)); vals.append(plistlib.UID(vuid.data + off))
    if base is None:
        sys.exit("no archive found")
    rootcls = shift(base["$objects"][base["$top"]["root"].data]["$class"], 0)
    objs.append({"$class": rootcls, "NS.keys": keys, "NS.objects": vals})
    base["$objects"] = objs; base["$top"] = {"root": plistlib.UID(len(objs) - 1)}
    os.makedirs(os.path.dirname(os.path.join(out, CTX)), exist_ok=True)
    plistlib.dump(base, open(os.path.join(out, CTX), "wb"), fmt=plistlib.FMT_BINARY)
    print("merged %d faces from %d parts -> %s" % (len(keys), len(parts), out))
    for k in keys: print("  ", objs[k.data])

main()
