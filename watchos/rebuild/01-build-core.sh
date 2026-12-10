#!/usr/bin/env bash
# Rebuild the watchOS 2.2.2 (13V604) N31 kernel bundle from a clean checkout.
#
#   bash rebuild/01-build-core.sh [<repo-root>]
#
# Produces:  <repo-root>/build/xnu-obj/DEVELOPMENT_ARM_S5L8740_N31/mach_kernel
#            <repo-root>/run/xnu_w221.bin   (self-loading bundle, loadable at 0x09e00000)
#
# The repo already carries the two core-side changes that matter:
#   * xnu/pexpert/arm/pe_s5l8740_n31.c  -> display_power OFF is ignored (the panel
#     must not blank, otherwise launchd restarts Carousel under the finger)
#   * watchos/patches/w2-display-live.patch -> the IOS7LeoDisplay surface rules
#     (NONBLACK-PICK etc.) that the compositor shim depends on
#
# If the working tree has uncommitted changes, apply rebuild/working-tree.patch
# first (see REBUILD.md step 0).
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
repo="$(cd "$here/../.." && pwd)"
# The workspace root (nano7-watchos) holds run/; the git repo is src/.
root="$(cd "$repo/.." && pwd)"
[ -d "$repo/xnu" ] || { echo "not a repo root: $repo" >&2; exit 1; }

BOOTARGS="rd=disk0 serial=3 debug=0x144 ios4=0 ios_ver=9 fips_mode=0 n31_native=1 n31_wq_p80=0 n31_board=N27AAP/Watch1,1 n31_armv7k=1 n31_cpusubtype=12 n31_shim_sctl=1 n31_cpu_mhz=684"

echo "== [1/4] core patch (watchos/patches/w2-display-live.patch)"
if grep -q "n31Watch2SwapCount" "$repo/xnu/iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/IOS7LeoDisplay.cpp"; then
    echo "   already applied - skipping"
else
    cd "$repo"
    patch -p1 --forward --reject-file=- < watchos/patches/w2-display-live.patch
fi

echo "== [2/4] building mach_kernel"
cd "$repo"
make -C n31 kernel -j"$(sysctl -n hw.ncpu)"

KERNEL="$repo/build/xnu-obj/DEVELOPMENT_ARM_S5L8740_N31/mach_kernel"
[ -f "$KERNEL" ] || { echo "no mach_kernel at $KERNEL" >&2; exit 1; }
echo "   mach_kernel: $(stat -f%z "$KERNEL") bytes"

echo "== [3/4] packing bundle"
mkdir -p "$repo/run"
python3 -I "$repo/n31/xboot/pack_bundle.py" \
    --kernel "$KERNEL" \
    --bootargs "$BOOTARGS" \
    --out "$root/run/xnu_w221.bin"

echo "== [4/4] done"
ls -la "$root/run/xnu_w221.bin"
echo "next: bash rebuild/02-build-shim.sh"
