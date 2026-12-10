#!/bin/bash
# Deploy the watchOS 4.3.2 (15U70) bundle + image to a real iPod nano 7G.
#
# This is the watchOS 2.1 deployer with the 4.3.2 artifact names.  Same rules:
#   * run only with the iPod in DISK MODE (05ac:1267, volume mounted under /Volumes)
#   * the stock deployer hits EIO on this unit, so the image is copied in 500 MiB
#     dd waves with fsync, then the SHA-256 of the whole file is verified
#   * the NanoApps loader app hardcodes the kernel path /iOS/xnu_ios.bin, so the
#     bundle is installed under BOTH xnu_watchos.bin and xnu_ios.bin
#
# Usage: ./deploy-watchos43.sh [<volume-mount>]
#   default volume: first /Volumes/* that contains an iOS/ directory
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
dist="${DIST:-$here/../../dist/watchos-4.3.2}"
bundle="$dist/xnu_watchos.bin"
img="$dist/watchOS 4.3.2.img"
dst_name="watchOS 4.3.2.img"
wave_mb=${WAVE_MB:-500}

[ -f "$bundle" ] || { echo "missing bundle: $bundle (run package-watchos43.sh first)"; exit 1; }
[ -f "$img" ] || { echo "missing image: $img (run package-watchos43.sh first)"; exit 1; }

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
    printf '%s\n' "$dst_name" > "$vol/Apps/.nanoboot_autostart"
    echo "[boot] armed loader marker /Apps/.nanoboot_autostart -> $dst_name"
fi
ls -la "$vol/iOS/" | sed 's/^/[after] /'
df -h "$vol" | sed 's/^/[space] /'
echo "[done] eject, then power-cycle and pick '$dst_name' in the NanoApps loader UI"
echo "[note] the loader reads /iOS/xnu_ios.bin; keep that name in place when you edit the bundle"
