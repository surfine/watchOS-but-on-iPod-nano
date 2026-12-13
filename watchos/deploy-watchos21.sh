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
#   watchOS 2.2.2: DIST=<dir> IMG="<dir>/watchOS 2.2.2.img" ./deploy-watchos21.sh
#   default volume: first /Volumes/* that contains an iOS/ directory
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
dist="${DIST:-$here/../../dist/watchos-2.1}"
bundle="$dist/xnu_watchos.bin"
img="${IMG:-$dist/watchOS 2.1.img}"   # IMG: another image, e.g. watchOS 2.2.2.img
# The NanoApps loader app (iOS.nanoapp) only lists files in /iOS that start with "iOS"
# and end with ".img" (scan_dir_for_images), and it derives ios_ver from that name.  So on
# the device the image must be called "iOS 9.img" (ios_ver=9) - "watchOS 2.1.img" is
# ignored by the loader and Auto-Boot never finds it.
dst_name="iOS 9.img"
legacy_name="watchOS 2.1.img"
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

# The loader app rewrites the bundle's bootargs with its own cmdline
# ("rd=disk0 serial=3 debug=0x144 ios4=N ios_ver=N fips_mode=0 n31_native=1
#  [n31_primary_565=1] n31_nand_rw=N"), which drops every key our kernels actually parse
# (n31_armv7k, n31_cpusubtype, n31_shim_sctl, n31_wq_p80, n31_board, n31_noui, n31_debug).
# lock_bundle_cmdline.py appends a "restore" region to the bundle so the loader's rewrite is
# overwritten again by our own cmdline before the kernel entry runs.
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
# The loader name is the only one that works; drop the legacy copy to reclaim NAND space
# (the /iOS partition on this unit is only 15.8 GB and the images are 2.7-3.1 GB each).
if [ -f "$vol/iOS/$legacy_name" ]; then
    rm -f "$vol/iOS/$legacy_name"
    sync
    echo "[cleanup] removed legacy $legacy_name (loader only accepts 'iOS *.img')"
fi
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
