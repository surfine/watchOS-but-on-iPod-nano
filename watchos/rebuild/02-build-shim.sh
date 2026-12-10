#!/usr/bin/env bash
# Build the armv7k compositor shim (libn31ui.dylib) for watchOS 2.2.2 and 2.1.
#
#   bash rebuild/02-build-shim.sh [<repo-root>] [2.2.2|2.1]
#
# The shim mask (CAP_HOOKS) selects behaviour. The two masks that are known-good:
#
#   2.2.2 (13V604)  0x8F28007f   -> run/re/libn31ui_w22u.dylib
#   2.1             0xA8007F     -> run/re/libn31ui_w21tick.dylib
#
# NEVER use a mask containing 0x10000. That bit is the watchOS 3.0 trace table;
# on 2.x it swizzles into classes such as Carousel and launchd enters a crash
# loop (diagnostic bit is 0x10000000 instead).
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
repo="$(cd "$here/../.." && pwd)"
# The workspace root (nano7-watchos) holds run/; the git repo is src/.
root="$(cd "$repo/.." && pwd)"
line="${2:-2.2.2}"

case "$line" in
    2.2.2) mask=0x8F28007f; out="$root/run/re/libn31ui_w22u.dylib" ;;
    2.1)   mask=0xA8007F;   out="$root/run/re/libn31ui_w21tick.dylib" ;;
    # The face tour: the same shim plus bit 0x20000000, which makes it walk
    # every watch face the system ships so one boot can photograph them all.
    tour)  mask=0xAF28007f; out="$root/run/re/libn31ui_w22tour.dylib" ;;
    # The create build: builds one face that is not in the library, the
    # style comes from /var/mobile/n31_face_style inside the guest.
    create) mask=0xCF28007f; out="$root/run/re/libn31ui_w22create.dylib" ;;
    # The face renderer: builds the face class of a style directly and puts
    # its view controller on screen.
    face)  mask=0xAF2800FF; out="$root/run/re/libn31ui_w22face.dylib" ;;
    *) echo "usage: $0 [repo-root] [2.2.2|2.1|tour|create|face]" >&2; exit 1 ;;
esac

mkdir -p "$root/run/re"
echo "== building shim for $line with CAP_HOOKS=$mask"
cd "$repo/watchos"
CAP_HOOKS="$mask" ./build-shim-armv7k.sh shims/caprobe.c "$out"
echo "   $out  $(stat -f%z "$out") bytes  $(md5 -q "$out")"
echo "next: bash rebuild/03-install-shim.sh <image.hfs> <dylib>"
