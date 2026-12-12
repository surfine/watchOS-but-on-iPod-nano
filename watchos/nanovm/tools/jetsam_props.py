#!/usr/bin/env python3
"""Summarise a watchOS jetsamproperties plist and the launchd plists'
JetsamProperties into one table (T11). usage: jetsam_props.py ROOT [target]"""
import glob, os, plistlib, sys, collections
root = sys.argv[1]; tgt = sys.argv[2] if len(sys.argv) > 2 else "N27a"
jp = plistlib.load(open(f"{root}/System/Library/LaunchDaemons/com.apple.jetsamproperties.{tgt}.plist", "rb"))
v = jp.get("Version4", jp)
rows = {}
for kind in ("Daemon", "App"):
    for sect in ("Default", "Override"):
        for name, props in (v.get(kind, {}).get(sect, {}) or {}).items():
            if name == "Global":
                continue
            rows.setdefault((kind, name), {}).update({f"{sect}.{k}": val for k, val in props.items()})
keys = collections.Counter(k for r in rows.values() for k in r)
print("# keys in jetsamproperties:", dict(keys))
# launchd plists
ld = {}
for p in glob.glob(f"{root}/System/Library/LaunchDaemons/*.plist") + glob.glob(f"{root}/System/Library/NanoLaunchDaemons/*.plist"):
    try:
        d = plistlib.load(open(p, "rb"))
    except Exception:
        continue
    if not isinstance(d, dict) or "Label" not in d:
        continue
    j = d.get("JetsamProperties") or {}
    ld[d["Label"]] = j
print("# launchd plists:", len(ld), "with JetsamProperties:", sum(1 for j in ld.values() if j))
jk = collections.Counter(k for j in ld.values() for k in j)
print("# JetsamProperties keys:", dict(jk))
interesting = ("Carousel", "mediaserverd", "backboardd", "SpringBoard", "Music", "nano", "audio", "touch", "hid",
               "locationd", "bluetoothd", "powerd", "timed", "configd", "launchd", "assertiond", "sharingd", "companion")
print("\n# label\tJetsamPriority\tJetsamMemoryLimit\tother(launchd)\tjetsamprops")
for lab in sorted(ld):
    j = ld[lab]
    jp_row = rows.get(("Daemon", lab), {})
    if j or jp_row or any(s.lower() in lab.lower() for s in interesting):
        pri = j.get("JetsamPriority", ""); lim = j.get("JetsamMemoryLimit", "")
        other = {k: v for k, v in j.items() if k not in ("JetsamPriority", "JetsamMemoryLimit")}
        if pri != "" or lim != "" or other or any(k for k in jp_row if "Limit" in k or "Priority" in k):
            print(f"{lab}\t{pri}\t{lim}\t{other}\t{jp_row}")
