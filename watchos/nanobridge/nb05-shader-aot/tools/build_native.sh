#!/bin/bash
# Generate native C for the corpus (both write-back modes) and build the Mac test/replay binaries
# and the emulated-ARM harnesses. Usage: tools/build_native.sh
set -euo pipefail
cd "$(dirname "$0")/.."
W=nanogles-work/sw; CID=$(tools/converter_id.sh $W)
CC=(clang -O2 -w "-DNGSL_CONVERTER_SHA=\"$CID\"" -I$W)
clang -O2 -w -I$W -o build/ngsl_native tools/ngsl_native.c $W/ngsl.c $W/ngsl_cache.c -lm
build/ngsl_native -wb all build/native_all.c corpus/src/*.glsl
build/ngsl_native -wb live build/native_live.c corpus/src/*.glsl
for m in all live; do
  "${CC[@]}" -o build/native_test_$m tests/native_test.c build/native_$m.c $W/ngsl.c $W/ngsl_cache.c -lm
  "${CC[@]}" -o build/replay_$m tests/replay.c build/native_$m.c $W/ngsl.c $W/ngsl_cache.c -lm
  emu/build.sh build/native_$m.c build/emu_$m.elf 2>&1 | grep -v RWX || true
done
echo "converter $CID"
