#!/bin/bash
# Deploy the watchOS 2.1 (13S661) bundle + image to a real iPod nano 7G.
#
# Run this only with the iPod in DISK MODE (05ac:1267, its volume mounted under /Volumes).
# On this unit the stock deployer hits EIO, so we copy in 500 MiB dd waves with fsync and
# verify the SHA-256 of the whole file afterwards (same procedure as deploy-watchos1.sh).
#
# IMPORTANT — naming: the NanoApps loader app (iOS.nanoapp) hardcodes the kernel path
# /iOS/xnu_ios.bin (it prints 'Missing /iOS/xnu_ios.bin'). A file named xnu_watchos.bin
# alone is therefore inert, so this script installs the bundle under BOTH names:
#   /iOS/xnu_watchos.bin  - the canonical watchOS bundle name
#   /iOS/xnu_ios.bin     - the name the current loader actually reads (previous one backed up)
# and points the one-shot autostart marker at the watchOS image.
#
# Usage: ./deploy-watchos21.sh [<volume-mount>]
#   default volume: first /Volumes/* that contains an iOS/ directory
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
dist="${DIST:-$here/../../dist/watchos-2.1}"
bundle="$dist/xnu_watchos.bin"
img="$dist/watchOS 2.1.img"
dst_name="watchOS 2.1.img"
wave_mb=${WAVE_MB:-500}

[ -f "$bundle" ] || { echo "missing bundle: $bundle (run package-watchos21.sh first)"; exit 1; }
[ -f "$img" ] || { echo "missing image: $img (run package-watchos21.sh first)"; exit 1; }

vol=${1:-}
if [ -z "$vol" ]; then
    for v in /Volumes/*; do
        [ -d "$v/iOS" ] && { vol="$v"; break; }
    done
fi
[ -n "$vol" ] && [ -d "$vol/iOS" ] || { echo "no mounted iPod volume with iOS/ found (disk mode?)"; exit 1; }
echo "target volume: $vol"

mkdir -p "$here/../../backup"
if [ -f "$vol/iOS/xnu_ios.bin" ] && [ ! -f "$here/../../backup/xnu_ios.bin.orig" ]; then
    cp -c "$vol/iOS/xnu_ios.bin" "$here/../../backup/xnu_ios.bin.orig"
    echo "[backup] existing xnu_ios.bin -> backup/xnu_ios.bin.orig ($(stat -f%z "$here/../../backup/xnu_ios.bin.orig") B)"
fi
ls -la "$vol/iOS/" | sed 's/^/[before] /'
df -h "$vol" | sed 's/^/[space] /'

echo "[kernel] installing $bundle (as xnu_watchos.bin and xnu_ios.bin)"
cp "$bundle" "$vol/iOS/xnu_watchos.bin"
cp "$bundle" "$vol/iOS/xnu_ios.bin"
sync

dst="$vol/iOS/$dst_name"
total=$(stat -f%z "$img")
done_bytes=0
rm -f "$dst"
while [ "$done_bytes" -lt "$total" ]; do
    this=$(( wave_mb * 1024 * 1024 ))
    [ $(( done_bytes + this )) -gt "$total" ] && this=$(( total - done_bytes ))
    echo "[wave] offset=$done_bytes len=$this"
    dd if="$img" of="$dst" bs=1048576 skip=$(( done_bytes / 1048576 )) \
       count=$(( (this + 1048575) / 1048576 )) conv=fsync 2>&1 | tail -1
    done_bytes=$(( done_bytes + this ))
done
sync
echo "[verify] sha256 (may take a minute)"
a=$(shasum -a 256 "$img" | cut -d' ' -f1)
b=$(shasum -a 256 "$dst" | cut -d' ' -f1)
echo "  src: $a"
echo "  dst: $b"
[ "$a" = "$b" ] || { echo "SHA-256 MISMATCH"; exit 1; }
if [ -d "$vol/Apps" ]; then
    # NOTE: this marker is read by the NanoApps loader app (iOS.nanoapp) - its binary contains
    # the strings "/Apps/.nanoboot_autostart" and "Auto Boot iOS". The resident firmware itself
    # does not look at it (the resident copy in this workspace has no such strings), so on a
    # device whose resident does not hand off to the loader you must pick the image by hand
    # in the loader UI. Unverified on real hardware from this workspace.
    printf '%s\n' "$dst_name" > "$vol/Apps/.nanoboot_autostart"
    echo "[boot] armed loader marker /Apps/.nanoboot_autostart -> $dst_name"
fi
ls -la "$vol/iOS/" | sed 's/^/[after] /'
df -h "$vol" | sed 's/^/[space] /'
echo "[done] eject, then power-cycle and pick '$dst_name' in the NanoApps loader UI"
echo "[note] the loader reads /iOS/xnu_ios.bin; keep that name in place when you edit the bundle"
