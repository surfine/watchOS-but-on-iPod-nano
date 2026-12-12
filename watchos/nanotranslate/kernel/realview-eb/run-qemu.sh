#!/bin/bash
# Boot the ARM_RVEB_V6 XNU on Homebrew QEMU (realview-eb + arm1176).
# Serial (PL011 UART0) goes to stdout. Usage: realview-eb/run-qemu.sh [seconds, default 60]
# Not NanoEmu: this uses /opt/homebrew/bin/qemu-system-arm only.
HERE="$(cd "$(dirname "$0")" && pwd -P)"
SECS="${1:-60}"
exec timeout "$SECS" /opt/homebrew/bin/qemu-system-arm \
    -M realview-eb -cpu arm1176 -m 256 \
    -kernel "$HERE/out/uImage" \
    -append "debug=0x16e serial=3 -v" \
    -display none -serial stdio -monitor none
