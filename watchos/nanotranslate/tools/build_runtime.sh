#!/bin/bash
# Regenerate nt/runtime_fma64.s (appended to xlate.RUNTIME_S) from nt/runtime_fma64.c.
# Integer-only ARMv6 code; directives that would change the section, the FPU or the
# architecture for the code assembled after it are dropped.
set -euo pipefail
cd "$(dirname "$0")/.."
arm-none-eabi-gcc -S -O2 -march=armv6kz -marm -mfloat-abi=hard -mfpu=vfpv2 -mgeneral-regs-only \
    -ffreestanding -fno-builtin -fno-asynchronous-unwind-tables -o - nt/runtime_fma64.c |
  grep -v -E '^\s*\.(section\s+\.note|ident|eabi_attribute|file|fpu|arch|cpu|syntax)\b' > nt/runtime_fma64.s
printf '\t.text\n\t.arm\n' >> nt/runtime_fma64.s
# no calls into libgcc: the blob is linked without it
if grep -E '\bbl\s+__' nt/runtime_fma64.s; then echo "runtime_fma64.s calls libgcc" >&2; exit 1; fi
