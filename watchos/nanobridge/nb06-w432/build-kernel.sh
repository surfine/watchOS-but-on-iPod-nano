#!/bin/bash
# Rebuild the NB-06 watchOS 4.3.2 kernel from patches.
#
#   ./build-kernel.sh base   -> cd32132 xnu/n31 + src patches 0007..0015      (nb06a)
#   ./build-kernel.sh fix    -> base + nb06-0001 + nb06-0002                  (nb06b)
#   ./build-kernel.sh fix3   -> fix + nb06-0003 (trap 50, RCV_SYNC_WAIT)        (nb06c)
#   ./build-kernel.sh fix4   -> fix3 + nb06-0004 (4 L2 tables per page)
#   ./build-kernel.sh fix5   -> fix4 + nb06-0005 (nest the whole shared region; boot-arg nb06_nest=1)
#
# The tree lives under /private/tmp/nb06/k-<mode>: the xnu Makefile breaks on
# paths with spaces.  src/ is only read (git archive, cp -c), never written.
# mach_kernel embeds the build time, so its sha256 differs between rebuilds.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
SRC="${SRC:?set SRC to the repository root}"
mode=${1:?base|fix|fix3|fix4|fix5}
w=/private/tmp/nb06/k-$mode
BOOTARGS="${BOOTARGS:-rd=disk0 serial=3 debug=0x144 ios_ver=10 n31_native=1 n31_ctl=1 n31_debug=1 launchd_log_serial=1 fips_mode=0}"
[ ${#BOOTARGS} -le 120 ] || { echo "bootargs longer than 120 chars: launchd reads only 128 bytes"; exit 1; }

rm -rf "$w"; mkdir -p "$w/build"
git -C "$SRC" archive cd32132 xnu n31 | tar -x -C "$w"
cp -cR "$SRC/nokextd" "$w/"
cp -cR "$SRC/build/cctools-port" "$SRC/build/ld64" "$w/build/"
cd "$w"
ap() { patch -p1 -s --no-backup-if-mismatch < "$1"; echo "  applied $(basename "$1")"; }
for n in 0007 0008 0009 0010; do ap "$(ls "$SRC"/watchos/patches/$n-*.patch)"; done
# 0011: four of five hunks apply; the fifth is nb06-0000
patch -p1 --no-backup-if-mismatch -r - < "$(ls "$SRC"/watchos/patches/0011-*.patch)" >/dev/null || true
ap "$here/patches/nb06-0000-0011-hunk-rebase.patch"
for n in 0012 0013 0014 0015; do ap "$(ls "$SRC"/watchos/patches/$n-*.patch)"; done
if [ "$mode" = fix ] || [ "$mode" = fix3 ] || [ "$mode" = fix4 ] || [ "$mode" = fix5 ]; then
    ap "$here/patches/nb06-0001-trap43-mach-generate-activity-id.patch"
    ap "$here/patches/nb06-0002-proc-pidinfo-regionpathinfo2.patch"
fi
{ [ "$mode" = fix3 ] || [ "$mode" = fix4 ] || [ "$mode" = fix5 ]; } && ap "$here/patches/nb06-0003-trap50-special-reply-port.patch"
{ [ "$mode" = fix4 ] || [ "$mode" = fix5 ]; } && ap "$here/patches/nb06-0004-pmap-l2-share.patch"
[ "$mode" = fix5 ] && ap "$here/patches/nb06-0005-shared-region-nest.patch"
make -C n31 kernel -j"$(sysctl -n hw.ncpu)" > "$w/build.log" 2>&1 || { tail -20 "$w/build.log"; exit 1; }
k="$w/build/xnu-obj/DEVELOPMENT_ARM_S5L8740_N31/mach_kernel"
python3 -I n31/xboot/pack_bundle.py --kernel "$k" --bootargs "$BOOTARGS" --out "$w/xnu_nb06_$mode.bin" | tail -1
shasum -a 256 "$k" "$w/xnu_nb06_$mode.bin"
