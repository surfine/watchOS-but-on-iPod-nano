#!/bin/bash
# Build one ARMv6 ELF holding our runtime helpers / replacements and the prior-art
# routines they compete with, then run bench.py on the Unicorn ARM1176 model.
#   bash tools/prior_art_bench/build.sh       (from NanoTranslate/)
set -e
cd "$(dirname "$0")/../.."
ROOT="$(cd .. && pwd)"
O="${TMPDIR:-/tmp}/nt-prior-art-bench"; rm -rf "$O"; mkdir -p "$O"
EDK="$ROOT/../third_party/NanoEmu/emulator/vendor/qemu-9.1.2/roms/edk2/ArmPkg/Library/CompilerIntrinsicsLib/Arm"
.venv/bin/python -c "import sys;sys.path.insert(0,'.');from nt import xlate;open('$O/rt.s','w').write('.syntax unified\n.arm\n.text\n'+xlate.RUNTIME_S)"
# darwin-on-arm osfmk/arm/crt/udivsi3.s (Apple, BSD): macros expanded, divided syntax
{ echo ".syntax divided"; sed -e 's/^#include.*//' -e 's/EnterARM(\(.*\))/.globl darwin\1\n.p2align 2\ndarwin\1:/' \
  -e 's/\bl\([0-9]\)\b/dl\1/g' -e 's/ldmfdeq/ldmeqfd/' prior-art/darwin-on-arm-xnu/osfmk/arm/crt/udivsi3.s; } > "$O/darwin_udiv.s"
# edk2 ArmPkg CompilerIntrinsicsLib memmove.S (ARM Ltd, BSD-2-Clause-Patent)
sed -e 's/^#include.*//' -e 's/ASM_FUNC(memmove)/.globl edk2_memmove\n.p2align 2\nedk2_memmove:/' "$EDK/memmove.S" > "$O/edk2_memmove.s"
F=(-c -O2 -march=armv6kz -marm -mfpu=vfpv2 -mfloat-abi=hard -ffreestanding -fno-builtin -fno-tree-loop-distribute-patterns)
arm-none-eabi-gcc "${F[@]}" -o "$O/ours_mm.o" tools/prior_art_bench/c_memmove.c
arm-none-eabi-gcc "${F[@]}" -o "$O/ours_ms.o" tools/prior_art_bench/c_memset.c
arm-none-eabi-gcc "${F[@]}" -o "$O/n72_ms.o" replacements/n72_memset.S
# musl v1.2.5 memmove.c (MIT) + arm/memcpy.S (Android, BSD-2): renamed musl_memmove / musl_memcpy
M=prior-art/musl-v1.2.5
perl -pe 's/\bmemcpy\b/musl_memcpy/g' "$M/memcpy.S" > "$O/musl_memcpy.S"
perl -pe 's/^#include <string.h>/#include <stddef.h>\nvoid *musl_memcpy(void *, const void *, size_t);/; s/\bmemmove\b/musl_memmove/; s/\bmemcpy\(/musl_memcpy(/' "$M/memmove.c" > "$O/musl_memmove.c"
arm-none-eabi-gcc "${F[@]}" -o "$O/musl_mc.o" "$O/musl_memcpy.S"
arm-none-eabi-gcc "${F[@]}" -o "$O/musl_mm.o" "$O/musl_memmove.c"
for f in rt darwin_udiv edk2_memmove; do arm-none-eabi-as -march=armv6kz -mfpu=vfpv2 -mfloat-abi=hard -o "$O/$f.o" "$O/$f.s"; done
arm-none-eabi-ld -Ttext=0x10000 -e 0x10000 -o "$O/all.elf" "$O"/*.o
arm-none-eabi-objcopy -O binary "$O/all.elf" "$O/all.bin"
.venv/bin/python tools/prior_art_bench/bench.py "$O"
