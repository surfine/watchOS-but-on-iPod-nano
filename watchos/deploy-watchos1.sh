#!/bin/bash
# Deploy the watchOS 1.0 (12S12130e, SwitchBoard) image + our XNU bundle to iPod nano 7G.
#
# Run this only with the iPod in DISK MODE (05ac:1267, its volume mounted under /Volumes).
# On this unit the stock deployer hits EIO, so we copy in 500 MiB dd waves with fsync and
# verify the SHA-256 of the whole file afterwards (same procedure used for the iOS 4.2.1
# and SwitchBoard 8B117 deployments).
#
# Usage: ./deploy-watchos1.sh [<volume-mount>]
#   default volume: first /Volumes/* that contains an iOS/ directory
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
img="$here/run/images/wos1-tile.hfs"          # CurrentPage=0, 12 launchd jobs
bundle="$here/xnu_ios_wos1_deploy.bin"
dst_name="iOS 8 watch.img"
wave_mb=${WAVE_MB:-500}

[ -f "$img" ] || { echo "missing image: $img"; exit 1; }
[ -f "$bundle" ] || { echo "missing bundle: $bundle"; exit 1; }

vol=${1:-}
if [ -z "$vol" ]; then
    for v in /Volumes/*; do
        [ -d "$v/iOS" ] && { vol=$v; break; }
    done
fi
[ -n "$vol" ] && [ -d "$vol/iOS" ] || { echo "no mounted iPod volume with iOS/ found (disk mode?)"; exit 1; }
echo "target volume: $vol"

mkdir -p "$here/backup"
if [ -f "$vol/iOS/xnu_ios.bin" ] && [ ! -f "$here/backup/xnu_ios.bin.orig" ]; then
    cp -c "$vol/iOS/xnu_ios.bin" "$here/backup/xnu_ios.bin.orig"
    echo "[backup] existing xnu_ios.bin -> backup/xnu_ios.bin.orig ($(stat -f%z "$here/backup/xnu_ios.bin.orig") B)"
fi
ls -la "$vol/iOS/" | sed 's/^/[before] /'
df -h "$vol" | sed 's/^/[space] /'

echo "[kernel] installing $bundle"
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
    echo "[boot] armed one-shot /Apps/.nanoboot_autostart -> $dst_name"
fi
ls -la "$vol/iOS/" | sed 's/^/[after] /'
df -h "$vol" | sed 's/^/[space] /'
echo "[done] eject, then power-cycle: the bootloader boots '$dst_name' once"
