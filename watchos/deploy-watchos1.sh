#!/bin/bash
# Deploy the watchOS 1.0 (12S12130e, SwitchBoard) image + our XNU bundle to iPod nano 7G.
#
# Run this only with the iPod in DISK MODE (05ac:1267, its volume mounted under /Volumes).
# On this unit the stock deployer hits EIO, so we copy in 500 MiB dd waves with fsync and
# verify the SHA-256 of the whole file afterwards (same procedure used for the iOS 4.2.1
# and SwitchBoard 8B117 deployments).
#
# Usage: ./deploy-watchos1.sh [<volume-mount>]
#        IMG=<image> BUNDLE=<kernel> ./deploy-watchos1.sh   (another ios_ver=8 system)
#   default volume: first /Volumes/* that contains an iOS/ directory
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
dist="${DIST:-$here/../../dist/watchos-1.0}"
img="${IMG:-$dist/watchOS 1.0.img}"        # CurrentPage=0, 12 launchd jobs
bundle="${BUNDLE:-$dist/xnu_watchos.bin}"  # ios_ver=8 bundle (n31_nand_rw=1)
# IMG and BUNDLE can point at another ios_ver=8 system, e.g. Sightglass.img + xnu_sightglass.bin
# The NanoApps loader app only lists /iOS files that start with "iOS" and end with
# ".img", and it derives ios_ver from that name -> the device copy must be "iOS 8.img"
# (ios_ver=8).  "watchOS 1.0.img" is ignored by the loader.
dst_name="iOS 8.img"
legacy_name="watchOS 1.0.img"
wave_mb=${WAVE_MB:-500}

[ -f "$img" ] || { echo "missing image: $img (run package-watchos1.sh first)"; exit 1; }
[ -f "$bundle" ] || { echo "missing bundle: $bundle (run package-watchos1.sh first)"; exit 1; }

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

# The NanoApps loader app (iOS.nanoapp) hardcodes /iOS/xnu_ios.bin, so the bundle has to be
# installed under BOTH names; xnu_watchos.bin alone is inert.  The previous kernel is backed up
# above.  NOTE: the loader only ever reads xnu_ios.bin, so a watchOS 2.1 image needs the 2.1
# bundle there and a watchOS 1.0 image needs this one - swap both together.
# Lock the bundle's bootargs so the loader app's own cmdline cannot overwrite ours
# (it drops n31_armv7k / n31_cpusubtype / n31_shim_sctl / n31_wq_p80 / n31_board / n31_noui).
locked="$(mktemp -t n31bundle)"
python3 -I "$here/tools/lock_bundle_cmdline.py" "$bundle" "$locked" | sed 's/^/[lock] /'
echo "[kernel] installing $locked (as xnu_watchos.bin and xnu_ios.bin)"
cp "$locked" "$vol/iOS/xnu_watchos.bin"
cp "$locked" "$vol/iOS/xnu_ios.bin"
sync

dst="$vol/iOS/$dst_name"
total=$(stat -f%z "$img")
done_bytes=0
rm -f "$dst"
# The wave copy must write at an explicit output offset: "dd of=$dst skip=..." only skips the
# INPUT, so without seek= every wave truncates the file and rewrites it from offset 0 - the
# device ends up holding just the last wave.  Each wave is therefore written with
# seek=+conv=notrunc and then read back and compared with the source range.
while [ "$done_bytes" -lt "$total" ]; do
    this=$(( wave_mb * 1024 * 1024 ))
    [ $(( done_bytes + this )) -gt "$total" ] && this=$(( total - done_bytes ))
    skip_mb=$(( done_bytes / 1048576 ))
    cnt_mb=$(( (this + 1048575) / 1048576 ))
    echo "[wave] offset=$done_bytes len=$this"
    dd if="$img" of="$dst" bs=1048576 skip=$skip_mb seek=$skip_mb \
       count=$cnt_mb conv=notrunc 2>&1 | tail -1
    sync
    src_sum=$(dd if="$img" bs=1048576 skip=$skip_mb count=$cnt_mb 2>/dev/null | shasum -a 256 | cut -d' ' -f1)
    dst_sum=$(dd if="$dst" bs=1048576 skip=$skip_mb count=$cnt_mb 2>/dev/null | shasum -a 256 | cut -d' ' -f1)
    if [ "$src_sum" != "$dst_sum" ]; then
        echo "[wave] MISMATCH at offset=$done_bytes, rewriting"
        dd if="$img" of="$dst" bs=1048576 skip=$skip_mb seek=$skip_mb \
           count=$cnt_mb conv=notrunc 2>&1 | tail -1
        sync
        dst_sum=$(dd if="$dst" bs=1048576 skip=$skip_mb count=$cnt_mb 2>/dev/null | shasum -a 256 | cut -d' ' -f1)
        [ "$src_sum" = "$dst_sum" ] || { echo "[wave] STILL BAD at offset=$done_bytes"; exit 1; }
        echo "[wave] ok after rewrite"
    else
        echo "[wave] ok"
    fi
    done_bytes=$(( done_bytes + this ))
done
sync
echo "[verify] sha256 (may take a minute)"
a=$(shasum -a 256 "$img" | cut -d' ' -f1)
b=$(shasum -a 256 "$dst" | cut -d' ' -f1)
echo "  src: $a"
echo "  dst: $b"
[ "$a" = "$b" ] || { echo "SHA-256 MISMATCH"; exit 1; }
# The device resident (silver_resident) reads /iOS/.autoboot to pick the image it boots
# before the Home screen; arm it so a power-cycle lands in this image.
printf '%s
' "$dst_name" > "$vol/iOS/.autoboot"
sync
if [ ! -f "$vol/iOS/.autoboot" ]; then
    echo "[boot] ERROR: /iOS/.autoboot is missing after the write."
    echo "[boot]        The volume was probably mounted read-only. Without this marker the"
    echo "[boot]        nano boots its own system (05ac:1267) instead of watchOS."
    exit 1
fi
echo "[boot] armed /iOS/.autoboot -> $dst_name"
if [ -d "$vol/Apps" ]; then
    printf '%s\n' "$dst_name" > "$vol/Apps/.nanoboot_autostart"
    echo "[boot] armed one-shot /Apps/.nanoboot_autostart -> $dst_name"
fi
ls -la "$vol/iOS/" | sed 's/^/[after] /'
df -h "$vol" | sed 's/^/[space] /'
echo "[done] eject, then power-cycle and pick '$dst_name' in the NanoApps loader UI"
echo "[note] the loader reads /iOS/xnu_ios.bin; keep that name in place when you edit the bundle"
