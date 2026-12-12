#!/bin/bash
# NANOEMU_QEMU wrapper: the real NanoEmu binary plus the ntblocks plugin.
here="$(cd "$(dirname "$0")" && pwd)"
q="$here/../../../../third_party/NanoEmu/emulator/build/qemu-system-arm"
exec "$q" -plugin "file=$here/libntblocks.so,lo=${NTB_LO:-0x20000000},hi=${NTB_HI:-0x40000000},out=${NTB_OUT:?NTB_OUT}" "$@"
