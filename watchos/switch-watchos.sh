#!/bin/bash
# Switch the watchOS image AND its matching kernel on the connected iPod nano 7G.
#
# The NanoApps loader app hardcodes /iOS/xnu_ios.bin, so an image alone is not bootable:
# watchOS 2.1 needs the ios_ver=9 bundle, watchOS 1.0 needs the ios_ver=8 bundle.
# Use this script to swap both together, then eject and power-cycle.
#
# Usage: ./switch-watchos.sh <1.0|2.1> [<volume-mount>]
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
repo="$(cd "$here/../.." && pwd)"
want="${1:?usage: ./switch-watchos.sh <1.0|2.1> [volume]}"
# The loader app derives ios_ver from the image file name, and the repo source only
# lists images named "iOS *.img" (scan_dir_for_images).  On real hardware we verified that
# "iOS 9.img" is accepted (watchOS 2.1 booted), but we never verified that a non-"iOS"
# name is rejected by the older loader build that is actually on the device.
# So: use the loader-style name when it exists on the device, otherwise fall back to the
# plain name that is already there.
case "$want" in
    1.0) img="iOS 8.img";     alt="watchOS 1.0.img"; bundle="$repo/dist/watchos-1.0/xnu_watchos.bin" ;;
    2.1) img="iOS 9.img";     alt="watchOS 2.1.img"; bundle="$repo/dist/watchos-2.1/xnu_watchos.bin" ;;
    *) echo "unknown version: $want (use 1.0 or 2.1)"; exit 2 ;;
esac
[ -f "$bundle" ] || { echo "missing bundle: $bundle"; exit 1; }

vol="${2:-}"
if [ -z "$vol" ]; then
    for v in /Volumes/*; do
        [ -d "$v/iOS" ] && { vol="$v"; break; }
    done
fi
[ -n "$vol" ] && [ -d "$vol/iOS" ] || { echo "no mounted iPod volume with iOS/ found (disk mode?)"; exit 1; }
if [ ! -f "$vol/iOS/$img" ] && [ -f "$vol/iOS/$alt" ]; then
    img="$alt"
    echo "[switch] $vol/iOS/${img} is present (loader-style name absent) - using the file as it is"
fi
[ -f "$vol/iOS/$img" ] || { echo "missing image on device: $vol/iOS/$img (and $alt)"; exit 1; }

echo "[switch] version=$want image=$img"
# lock the bundle: the loader rewrites the bootargs with a cmdline that is missing the
# keys our kernels parse (n31_armv7k, n31_cpusubtype, n31_shim_sctl, n31_board, ...)
locked="$(mktemp -t n31bundle)"
python3 -I "$here/tools/lock_bundle_cmdline.py" "$bundle" "$locked" | sed 's/^/[lock] /'
cp "$locked" "$vol/iOS/xnu_watchos.bin"
cp "$locked" "$vol/iOS/xnu_ios.bin"
sync
# The device resident (silver_resident) reads /iOS/.autoboot, not the loader app's marker:
# with it armed the nano boots that image before the Home screen, and holding Home/Vol+ at
# power-on skips Auto-Boot for one boot.  Arm both so the resident and the loader agree.
printf '%s\n' "$img" > "$vol/iOS/.autoboot"
sync
if [ ! -f "$vol/iOS/.autoboot" ]; then
    echo "[switch] ERROR: /iOS/.autoboot is missing after the write."
    echo "[switch]        The volume was probably mounted read-only. Without this marker the"
    echo "[switch]        nano boots its own system (05ac:1267) instead of watchOS."
    exit 1
fi
echo "[switch] armed /iOS/.autoboot -> $img"
if [ -d "$vol/Apps" ]; then
    printf '%s\n' "$img" > "$vol/Apps/.nanoboot_autostart"
    echo "[switch] armed /Apps/.nanoboot_autostart -> $img"
fi
echo "[switch] kernel now:"; shasum -a 256 "$vol/iOS/xnu_ios.bin"
echo "[switch] expected: $(shasum -a 256 "$bundle" | cut -d' ' -f1)"
echo "[switch] done: eject, power-cycle, pick '$img' in the NanoApps loader UI"
