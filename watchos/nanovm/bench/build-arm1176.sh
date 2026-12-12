#!/bin/sh
# Bare-metal ARM1176 build of pagebench for QEMU versatilepb + semihosting.
# No newlib on this Mac: bench/baremetal/rt.c supplies the few libc pieces.
set -e
cd "$(dirname "$0")/.."
mkdir -p build
B=bench/baremetal
arm-none-eabi-gcc -O2 -mcpu=arm1176jzf-s -marm -mfloat-abi=soft -munaligned-access \
  -ffreestanding -nostdlib -nostdinc -isystem $B/include \
  -isystem "$(arm-none-eabi-gcc -print-file-name=include)" \
  -DLZ4_FREESTANDING=1 -DLZ4_memcpy=__builtin_memcpy -DLZ4_memmove=__builtin_memmove -DLZ4_memset=__builtin_memset \
  -DLZO_CFG_FREESTANDING=1 -DLZO_CFG_NO_UNALIGNED=1 -Wno-unused-function -T $B/link.ld \
  -o build/pagebench-arm1176.elf $B/start.S $B/rt.c bench/pagebench.c third_party/lz4/lz4.c \
  third_party/minilzo/minilzo.c third_party/wkdm/WKdmCompress.c third_party/wkdm/WKdmDecompress.c "$@" -lgcc
