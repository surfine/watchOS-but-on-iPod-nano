#!/bin/bash
# Swap ONLY the kernel bundle on a real iPod nano 7G - no image copy.
#
# The NanoApps loader app hardcodes /iOS/xnu_ios.bin, so the bundle must be
# installed under that name (and, for tidiness, under xnu_watchos.bin too).
# The loader rewrites the bootargs cmdline with a key set our kernels do not
# parse, so the bundle is first locked with lock_bundle_cmdline.py.
#
# Unlike deploy-watchos21.sh this never touches the 2.5 GB image: only the
# 4.6 MB kernel bundle is replaced.  That makes a cmdline-only change (for
# example n31_cpu_mhz=532) a seconds-long operation instead of a 2.5 GB copy.
#
# Usage: bash deploy-bundle-only.sh [<bundle.bin>] [<volume-mount>]
#
# Environment:
#   BUNDLE   bundle to install (default: dist/watchos-2.1/xnu_watchos.bin)
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
repo="$(cd "$here/../.." && pwd)"

if [ $# -ge 1 ]; then
    bundle="$1"
else
    bundle="$repo/dist/watchos-2.1/xnu_watchos.bin"
fi
if [ $# -ge 2 ]; then
    vol="$2"
else
    vol=""
fi

[ -f "$bundle" ] || { echo "missing bundle: $bundle"; exit 1; }

if [ -z "$vol" ]; then
    for v in /Volumes/*; do
        [ -d "$v/iOS" ] && { vol="$v"; break; }
    done
fi
[ -n "$vol" ] && [ -d "$vol/iOS" ] || {
    echo "no mounted iPod volume with an iOS/ directory."
    echo "Replug the USB cable: macOS dropped the volume when it was ejected."
    exit 1
}

echo "[deploy] volume: $vol"
echo "[deploy] bundle: $bundle ($(stat -f%z "$bundle") bytes)"

mkdir -p "$repo/backup"
stamp="$(date +%Y%m%d-%H%M%S)"
if [ -f "$vol/iOS/xnu_ios.bin" ]; then
    cp "$vol/iOS/xnu_ios.bin" "$repo/backup/xnu_ios.bin.$stamp"
    echo "[backup] current /iOS/xnu_ios.bin -> backup/xnu_ios.bin.$stamp"
fi

locked="$(mktemp -t n31bundle)"
python3 -I "$here/tools/lock_bundle_cmdline.py" "$bundle" "$locked" | sed 's/^/[lock] /'
cp "$locked" "$vol/iOS/xnu_watchos.bin"
cp "$locked" "$vol/iOS/xnu_ios.bin"
sync

want="$(shasum -a 256 "$locked" | cut -d' ' -f1)"
got1="$(shasum -a 256 "$vol/iOS/xnu_watchos.bin" | cut -d' ' -f1)"
got2="$(shasum -a 256 "$vol/iOS/xnu_ios.bin" | cut -d' ' -f1)"
echo "[verify] want $want"
echo "[verify] xnu_watchos.bin $got1"
echo "[verify] xnu_ios.bin     $got2"
if [ "$want" != "$got1" ] || [ "$want" != "$got2" ]; then
    echo "[verify] SHA-256 MISMATCH - the bundle on the device is not what we wrote"
    exit 1
fi

# The loader only lists files named "iOS *.img" and derives ios_ver from the
# name, and the resident firmware reads /iOS/.autoboot to pick the image.
#
# The image name is explicit, never "the first iOS*.img we find": a glob would
# sort iOS 8.img before iOS 9.img, and arming the wrong one would boot the
# device into a different OS than the bundle we just installed.
img="${IMG_NAME:-iOS 9.img}"
echo "[boot] images present in $vol/iOS:"
ls -1 "$vol/iOS"/*.img 2>/dev/null | sed 's|^|  |' || echo "  (none)"
if [ ! -f "$vol/iOS/$img" ]; then
    echo "[boot] ERROR: $vol/iOS/$img does not exist - refusing to arm .autoboot."
    echo "[boot]        Set IMG_NAME=<name> to point at the image this bundle belongs to."
    exit 1
fi
printf '%s\n' "$img" > "$vol/iOS/.autoboot"
sync
if [ ! -f "$vol/iOS/.autoboot" ]; then
    echo "[boot] ERROR: /iOS/.autoboot missing after write - volume is read-only"
    exit 1
fi
echo "[boot] armed /iOS/.autoboot -> $img"
if [ -d "$vol/Apps" ]; then
    printf '%s\n' "$img" > "$vol/Apps/.nanoboot_autostart"
    echo "[boot] armed /Apps/.nanoboot_autostart -> $img"
fi

ls -la "$vol/iOS/" | sed 's/^/[after] /'
echo "[done] eject the volume, then power-cycle the nano (Power button only;"
echo "       do NOT hold Home/Vol+, that skips Auto-Boot and boots the nano's own OS)"
