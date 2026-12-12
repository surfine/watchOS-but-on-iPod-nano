#!/bin/sh
# Regenerates src/n31lz4_extract.c from the nano 7 tree (read-only use).
cd "$(dirname "$0")/.."
Z=../../xnu/osfmk/vm/n31_zpager.c
s=$(grep -n "^#define LZ4_HASH_LOG" $Z | cut -d: -f1); e=$(grep -n "^ \* 2. Size-Classed" $Z | cut -d: -f1)
{ echo "/* Extracted verbatim from xnu/osfmk/vm/n31_zpager.c lines $s-$((e-2)) by tools/extract_n31lz4.sh"; echo " * for host/ARM1176 benchmarking. Do not edit; re-run the script. */"; echo '#include "n31lz4_shim.h"'; sed -n "${s},$((e-2))p" $Z; } > src/n31lz4_extract.c
