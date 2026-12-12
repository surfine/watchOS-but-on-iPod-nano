#!/bin/bash
# Build the Mac-side generator and the NGSB blob from corpus/src. Usage: tools/build_cache.sh [nanogles tree]
set -euo pipefail
cd "$(dirname "$0")/.."
NG="${1:-nanogles-work}"; W="$NG/sw"
CID=$(tools/converter_id.sh "$W")
clang -O2 -Wall -Wextra -Wno-unused-parameter -DNGSL_CONVERTER_SHA="\"$CID\"" -I"$W" -o build/ngsl_cachegen tools/ngsl_cachegen.c "$W/ngsl.c" "$W/ngsl_cache.c" -lm
DSC="${NT_DSC:?set NT_DSC to the watchOS 2.2.2 dyld_shared_cache_armv7k path}"
FWID=$(python3 -I -c "import sys;d=open(sys.argv[1],'rb').read(0x68);print(d[0x58:0x68].hex())" "$DSC")
mkdir -p build/cache
build/ngsl_cachegen -firmware 13V604 -fwid "$FWID" -target armv7k-hf -toolchain "$(clang --version | head -1)" \
    build/cache/ngsl_cache.bin build/cache/ngsl_cache_blob.c corpus/src/*.glsl
echo "converter $CID  firmware 13V604 dsc-uuid $FWID"
