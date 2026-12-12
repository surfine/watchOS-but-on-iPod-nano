#!/bin/sh
# Real nano 6 (N20, ARM1176JZF-S) build of pagebench -- WO-DEV-1, AWAITING A DEVICE.
# Differences from build-arm1176.sh: CP15 c15 cycle counter (BM_PMU), no
# semihosting (BM_DEVICE: output to a RAM buffer at 0x0A800000), linked at
# 0x09000000 inside N20 SDRAM (0x08000000-0x0BFFFFFF, docs/N20-MEMORY-MAP.md),
# away from the RetailOS framebuffer at 0x089c0000. Corpus is expected at
# 0x0A000000 (1 MiB = 256 pages). The RAM-only loader's own footprint is NOT
# known yet: check it against these addresses before running.
set -e
cd "$(dirname "$0")/.."
mkdir -p build
B=bench/baremetal
arm-none-eabi-gcc -O2 -mcpu=arm1176jzf-s -marm -mfloat-abi=soft -munaligned-access \
  -ffreestanding -nostdlib -nostdinc -isystem $B/include \
  -isystem "$(arm-none-eabi-gcc -print-file-name=include)" \
  -DBM_PMU=1 -DBM_DEVICE=1 \
  -DLZ4_FREESTANDING=1 -DLZ4_memcpy=__builtin_memcpy -DLZ4_memmove=__builtin_memmove -DLZ4_memset=__builtin_memset \
  -DLZO_CFG_FREESTANDING=1 -DLZO_CFG_NO_UNALIGNED=1 -Wno-unused-function -T $B/link_dev.ld \
  -o build/pagebench-n20.elf $B/start.S $B/rt.c bench/pagebench.c third_party/lz4/lz4.c \
  third_party/minilzo/minilzo.c third_party/wkdm/WKdmCompress.c third_party/wkdm/WKdmDecompress.c "$@" -lgcc
arm-none-eabi-objcopy -O binary build/pagebench-n20.elf build/pagebench-n20.bin
ls -l build/pagebench-n20.bin
