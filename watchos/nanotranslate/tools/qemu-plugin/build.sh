#!/bin/bash
# Build libntblocks.so against the QEMU source NanoEmu vendors (needs glib from pkg-config).
set -e
here="$(cd "$(dirname "$0")" && pwd)"
Q="${QEMU_SRC:-$here/../../../../third_party/NanoEmu/emulator/vendor/qemu-9.1.2}"
cd "$here"
cc -O2 -fPIC -I"$Q/include/qemu" $(pkg-config --cflags glib-2.0) -bundle -Wl,-undefined,dynamic_lookup \
   -o libntblocks.so ntblocks.c $(pkg-config --libs glib-2.0)
echo "built $here/libntblocks.so"
