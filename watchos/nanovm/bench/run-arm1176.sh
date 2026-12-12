#!/bin/sh
# Run pagebench on QEMU versatilepb/arm1176 with -icount shift=0.
# Numbers are dynamic instruction counts on an emulator, NOT ARM1176 cycles.
# usage: run-arm1176.sh <pages-file> <label> [max-pages]
set -e
HERE="$(cd "$(dirname "$0")/.." && pwd)"
PAGES="$1"; LABEL="$2"; MAX="${3:-1024}"
BYTES=$(( MAX * 4096 )); SZ=$(stat -f %z "$PAGES"); [ "$SZ" -lt "$BYTES" ] && BYTES=$SZ
T=$(mktemp -d); head -c $BYTES "$PAGES" > "$T/p.bin"; cp "$HERE/build/pagebench-arm1176.elf" "$T/pb.elf"
cd "$T"
QEMU=${QEMU:-/opt/homebrew/bin/qemu-system-arm}
"$QEMU" -M versatilepb -cpu arm1176 -m 256 -nographic -monitor none -icount shift=0 -semihosting \
  -device loader,file=p.bin,addr=0x08000000,force-raw=on \
  -append "mem:0x08000000:$BYTES $LABEL $MAX" -kernel pb.elf
rm -rf "$T"
