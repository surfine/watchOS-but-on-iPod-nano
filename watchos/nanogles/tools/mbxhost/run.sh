#!/bin/bash
# MBX-PLAN M1 host harness: builds the emulator's MBX renderer (nano7_mbxr.c,
# unmodified, against the QEMU stubs in stub/) and ngl.c into one host binary
# and compares the two on the watch-face quad. Output: build/mbxhost.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
ng="$(cd "$here/../.." && pwd)"                       # watchos/nanogles
src="$(cd "$ng/../.." && pwd)"                        # repo root (src)
mbxr="$src/third_party/NanoEmu/emulator/machine/hw/arm"
out="$here/build"
mkdir -p "$out"
glib_cflags="$(pkg-config --cflags glib-2.0)"
glib_libs="$(pkg-config --libs glib-2.0)"
clang -O1 -g -Wall -Wno-unused-parameter -I "$here/stub" $glib_cflags \
    -c "$mbxr/nano7_mbxr.c" -o "$out/nano7_mbxr.o"
clang -O1 -g -Wall -Wno-unused-parameter -I "$ng/sw" -I "$mbxr" \
    "$here/mbxhost.c" "$out/nano7_mbxr.o" \
    "$ng/sw/ngl.c" "$ng/sw/ngsl.c" "$ng/sw/ngsl_cache.c" \
    $glib_libs -lm -o "$out/mbxhost"
"$out/mbxhost" "$@"
